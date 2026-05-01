# 内核模块开发详解

> 内核模块是一段可以动态加载到运行中内核的代码。本项目的 fys_module 负责实时监控并展示系统调用活动。

---

## 一、fys_module 的功能

**功能**：每 3 秒采样一次 `syscall_counts[]`，计算各系统调用的每秒调用次数，以 Top 10 排行榜形式通过 `/proc/syscall_activity` 输出。

**使用**：
```bash
sudo insmod fys_module.ko      # 加载
cat /proc/syscall_activity     # 查看监控
sudo rmmod fys_module         # 卸载
```

---

## 二、模块的基本结构

```c
// ==================== 头文件 ====================
#include <linux/init.h>       /* module_init / module_exit */
#include <linux/module.h>      /* MODULE_LICENSE / MODULE_AUTHOR */
#include <linux/kernel.h>      /* printk / pr_info */
#include <linux/proc_fs.h>     /* proc_create / proc_remove */
#include <linux/uaccess.h>     /* copy_to_user */
#include <linux/timer.h>       /* timer_setup / mod_timer */
#include <linux/slab.h>        /* kmalloc / kfree */
#include <linux/string.h>      /* memset / memmove */

// ==================== 许可证 ====================
MODULE_LICENSE("GPL");          // 必须！否则 EXPORT_SYMBOL_GPL 无法访问

// ==================== 宏定义 ====================
#define PROCN  "syscall_activity"  /* /proc 文件名 */
#define MAXSC  512                  /* 系统调用号范围 */
#define REFS   3                    /* 采样间隔（秒） */
#define TN     10                   /* Top N 排行数量 */

// ==================== 外部符号 ====================
/*
 * syscall_counts 定义在 kernel/sys.c，已通过 EXPORT_SYMBOL(syscall_counts) 导出。
 * extern 声明：告诉编译器这个变量来自别的文件，运行时由 insmod 完成绑定。
 */
extern atomic_t syscall_counts[MAXSC];

// ==================== 数据缓冲区 ====================
/*
 * pv[]：previous value，上一轮的采样值
 * cv[]：current value，当前轮的采样值
 * rt[]：rate，每秒调用次数
 *
 * 采样流程（tcb 定时器回调）：
 *   1. pv = cv  （保存上一轮）
 *   2. cv = atomic_read(&syscall_counts[i])  （读取新值）
 *   3. rt[i] = (cv[i] - pv[i]) / REFS  （计算速率）
 */
static unsigned long pv[MAXSC];
static unsigned long cv[MAXSC];
static unsigned long rt[MAXSC];

// ==================== 系统调用名称表 ====================
static const char *nm[MAXSC];   /* 系统调用号 → 名称映射 */

/*
 * fnm()：fill names，初始化名称表
 * 只填充常见的，余下的在输出时显示为 "syscall[N]"
 */
static void fnm(void)
{
    memset((void *)nm, 0, sizeof(nm));
    nm[0]="read";    nm[1]="write";   nm[2]="open";    nm[3]="close";
    nm[9]="mmap";    nm[10]="mprotect";nm[11]="munmap";
    nm[16]="ioctl";  nm[21]="access"; nm[22]="pipe";
    nm[23]="select"; nm[39]="getpid"; nm[56]="clone";
    nm[57]="fork";   nm[59]="execve"; nm[60]="exit";
    nm[61]="wait4";  nm[186]="gettid";nm[202]="futex";
    nm[231]="exit_group";nm[257]="openat";nm[548]="my_syscall";
}

// ==================== 定时器回调 ====================
/*
 * tcb()：timer callback，每隔 REFS 秒被调用一次
 *
 * 工作：
 *   1. 把 cv 复制到 pv（memcpy）
 *   2. 读取最新的计数到 cv
 *   3. 计算每秒速率到 rt
 *   4. 重设定时器（mod_timer）
 */
static void tcb(struct timer_list *t)
{
    int i;
    memcpy(pv, cv, sizeof(pv));
    for (i = 0; i < MAXSC; i++)
        cv[i] = atomic_read(&syscall_counts[i]);
    for (i = 0; i < MAXSC; i++) {
        long d = cv[i] - pv[i];
        rt[i] = (d > 0) ? (d / REFS) : 0;
    }
    mod_timer(&tmr, jiffies + REFS * HZ);
}

// ==================== /proc 读函数 ====================
/*
 * rd()：cat /proc/syscall_activity 时被调用
 *
 * @fp：file 结构体（内核传给回调的文件状态）
 * @b：用户缓冲区地址（char __user * 表明是用户空间）
 * @ln：用户要求读取的字节数
 * @off：文件偏移量
 *
 * 返回值：实际写入的字节数（负数 = 错误）
 */
static ssize_t rd(struct file *fp, char __user *b, size_t ln, loff_t *off)
{
    char *tmp;
    int i, j, ti[TN] = {0};
    unsigned long tv[TN] = {0};
    int ps = 0;

    if (*off > 0)
        return 0;  /* 已读过了，第二次读返回 EOF */

    /*
     * kmalloc：在堆上分配内存（GFP_KERNEL = 普通分配，可以睡眠等待）
     * 为什么不用 char tmp[4096]？—— 内核栈只有 ~16KB，过大的栈数组会触发编译警告
     */
    tmp = kmalloc(4096, GFP_KERNEL);
    if (!tmp) return -ENOMEM;
    memset(tmp, 0, 4096);

    /*
     * Top-N 插入排序：
     * 遍历全部 512 个系统调用，维护一个大小为 TN=10 的有序列表。
     * 时间复杂度：O(MAXSC × TN) = 512 × 10 = 5120 次比较，极快。
     */
    for (i = 0; i < MAXSC; i++) {
        for (j = 0; j < TN; j++) {
            if (rt[i] > tv[j]) {
                memmove(&tv[j+1], &tv[j], (TN-1-j)*sizeof(unsigned long));
                memmove(&ti[j+1], &ti[j], (TN-1-j)*sizeof(int));
                tv[j] = rt[i]; ti[j] = i; break;
            }
        }
    }

    /* 格式化输出到 tmp 缓冲区 */
    ps += snprintf(tmp+ps, 4096-ps, "Syscall Monitor fys_module\n");
    ps += snprintf(tmp+ps, 4096-ps, "Kernel 6.12.22feiyesheng\n");
    ps += snprintf(tmp+ps, 4096-ps, "Top %d calls/sec:\n\n", TN);
    for (i = 0; i < TN; i++) {
        if (tv[i] == 0) break;
        if (nm[ti[i]])
            ps += snprintf(tmp+ps, 4096-ps, " %2d. %s [%d] %lu/s\n",
                           i+1, nm[ti[i]], ti[i], tv[i]);
        else
            ps += snprintf(tmp+ps, 4096-ps, " %2d. syscall[%d] %lu/s\n",
                           i+1, ti[i], tv[i]);
    }
    ps += snprintf(tmp+ps, 4096-ps, "\nRefresh: %ds\n", REFS);

    /* copy_to_user：安全地把内核数据拷贝到用户空间 */
    if (copy_to_user(b, tmp, ps)) { kfree(tmp); return -EFAULT; }
    kfree(tmp);
    *off = ps;
    return ps;
}

// ==================== proc 操作表 ====================
static const struct proc_ops po = {
    .proc_read = rd   /* 只实现读操作 */
};

// ==================== 模块初始化 ====================
static int __init ifn(void)
{
    int i;
    pr_info("[fys_module] loading\n");
    fnm();
    for (i = 0; i < MAXSC; i++)
        cv[i] = pv[i] = atomic_read(&syscall_counts[i]);  /* 读取初始值 */

    pe = proc_create(PROCN, 0444, NULL, &po);  /* 创建 /proc 文件 */
    if (!pe) return -ENOMEM;

    timer_setup(&tmr, tcb, 0);                  /* 初始化定时器 */
    mod_timer(&tmr, jiffies + REFS * HZ);      /* 启动定时器 */
    pr_info("[fys_module] ok\n");
    return 0;
}

// ==================== 模块退出 ====================
static void __exit efn(void)
{
    del_timer_sync(&tmr);   /* 等待定时器完成（安全删除）*/
    proc_remove(pe);        /* 删除 /proc 入口 */
    pr_info("[fys_module] unloaded\n");
}

// ==================== 入口/出口注册 ====================
module_init(ifn);   /* insmod 时调用 ifn() */
module_exit(efn);   /* rmmod 时调用 efn() */
```

---

## 三、关键 API 详解

### 3.1 proc_create()

```c
struct proc_dir_entry *proc_create(
    const char *name,        /* /proc 文件的名称，如 "syscall_activity" */
    umode_t mode,            /* 权限，0444 = 所有用户可读 */
    struct proc_dir_entry *parent,  /* 父目录，NULL 表示在 /proc 根下 */
    const struct proc_ops *ops      /* 操作函数表 */
);
```

创建 `/proc/syscall_activity` 后，用户执行 `cat /proc/syscall_activity`，内核会调用 `rd()` 函数。

### 3.2 timer_setup() + mod_timer()

```c
/* 初始化定时器，tcb 是定时器触发时调用的回调函数 */
timer_setup(&tmr, tcb, 0);

/* 设置定时器在 REFS 秒后触发（REFS × HZ 个 jiffies）*/
mod_timer(&tmr, jiffies + REFS * HZ);
```

**jiffies 和 HZ**：HZ 是每秒的时钟中断次数（通常 250 或 1000）。jiffies 是系统启动以来的总中断次数。

- `jiffies + 3 * HZ` = 3 秒后的 jiffies 值
- 定时器到期后，内核自动调用 `tcb()` 回调函数

### 3.3 kmalloc() 和 kfree()

```c
char *tmp = kmalloc(4096, GFP_KERNEL);  /* 分配 4096 字节 */
kfree(tmp);                             /* 必须释放！ */
```

**GFP_KERNEL** 表示"普通内核内存分配"，分配失败时会睡眠等待内存。对于需要睡眠的上下文（如进程上下文）这是合理的。但对于中断处理程序，应该用 GFP_ATOMIC。

**内存泄漏**：如果模块卸载时没有 kfree，模块虽然卸载了，但分配的内存没有归还，这就是"内存泄漏"。可以通过 `sudo slabtop` 或 `sudo cat /proc/meminfo` 观察到。

### 3.4 copy_to_user()

```c
copy_to_user(void __user *to, const void *from, unsigned long n);
```

把内核数据安全拷贝到用户空间。内核会检查 `to` 是否是合法的用户地址。如果 `to` 指向内核内存或非法地址，返回 -EFAULT，不会真的拷贝。

---

## 四、Makefile 详解

```makefile
obj-m := fys_module.o           # 编译成模块（.ko）
KERNELRELEASE := $(shell uname -r)  # 获取当前运行内核版本

all:
    make -C /lib/modules/$(KERNELRELEASE)/build M=$(PWD) modules

clean:
    make -C /lib/modules/$(KERNELRELEASE)/build M=$(PWD) clean
```

`make -C /lib/modules/.../build` 切换到内核构建系统目录，然后 `M=$(PWD)` 告诉内核构建系统"模块源码在当前目录"。

---

## 五、编译和加载

```bash
cd syscall-monitor/kernel_module/
make                    # 编译 → 生成 fys_module.ko
sudo insmod fys_module.ko     # 加载
cat /proc/syscall_activity    # 查看输出
sudo dmesg | tail             # 查看内核日志（模块加载信息）
sudo rmmod fys_module         # 卸载
```

---

## 六、可能遇到的问题

### Unknown symbol syscall_counts

原因：运行的内核不是修改后的版本，或者 `EXPORT_SYMBOL` 没有加。

解决：重新编译安装自定义内核，重启。

### /proc/syscall_activity 无内容

原因：定时器首次触发需要等待 REFS=3 秒。

解决：等 3 秒后再 cat，或者 `sudo dmesg | tail` 确认模块加载成功。

---

## 七、继续阅读

- [用户空间测试程序 →](06-userspace-program.md)
- [常见问题与调试 →](07-faq.md)
