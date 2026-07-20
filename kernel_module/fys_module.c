/**
 * fys_module.c — Linux 内核模块：实时系统调用监控
 * =================================================
 *
 * 【模块功能】
 *   每隔 3 秒采样一次系统调用计数器，计算各调用的每秒速率，
 *   通过 /proc/syscall_activity 以 Top 10 排行榜形式输出。
 *
 * 【使用方式】
 *   sudo insmod fys_module.ko     # 加载模块
 *   cat /proc/syscall_activity    # 查看监控输出
 *   sudo rmmod fys_module         # 卸载模块
 *
 * 【输出示例】
 *   Syscall Monitor fys_module
 *   Kernel <runtime-release>            ← 由 utsname()->release 读取
 *   Top 10 calls/sec:
 *
 *    1. getpid [39] 52/s
 *    2. read [0] 38/s
 *    3. write [1] 35/s
 *    4. futex [202] 24/s
 *    ...
 *   Refresh: 3s
 *
 * 【内核版本】
 *   需要使用本项目补丁编译的自定义内核。
 */

/* ─── 头文件 ─── */
#include <linux/init.h>          /* module_init / module_exit 宏定义 */
#include <linux/module.h>        /* MODULE_* 系列宏（License、Author 等） */
#include <linux/kernel.h>        /* printk / pr_info / pr_err */
#include <linux/proc_fs.h>       /* proc_create / proc_remove */
#include <linux/fs.h>            /* simple_read_from_buffer */
#include <linux/timer.h>         /* timer_setup / mod_timer */
#include <linux/slab.h>          /* kmalloc / kfree */
#include <linux/string.h>        /* memset / memcpy / memmove */
#include <linux/spinlock.h>      /* spin_lock_irqsave */
#include <linux/utsname.h>       /* utsname */
#include <linux/math64.h>        /* div_u64 */
#include <linux/syscall_stats.h> /* syscall_counts / MAX_SYSCALL_COUNT */

/* ─── GPL 许可证 ─── */
/*
 * Linux 内核模块必须声明许可证。
 * 只有 GPL 许可证的模块才能访问标记为 EXPORT_SYMBOL_GPL 的符号。
 * syscall_counts 在 kernel/sys.c 中使用的是 EXPORT_SYMBOL_GPL，
 * 所以这里必须用 "GPL"。
 */
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Fei Yesheng");
MODULE_DESCRIPTION("Syscall Monitor - Top 10 syscall activity per second");
MODULE_VERSION("1.1");

/* ─── 宏定义 ─── */
#define PROCN  "syscall_activity"  /* /proc 文件的名称 */
#define REFS   3                   /* 采样间隔（秒） */
#define TN     10                  /* Top N 排行榜显示前几名 */

/* ─── proc 接口 ─── */
static struct proc_dir_entry *pe;   /* /proc/syscall_activity 条目指针 */

/* ─── 内核定时器 ─── */
/*
 * tmr：内核软件定时器，基于 jiffies/HZ 工作。
 * timer_setup() 初始化，mod_timer() 设置触发时间。
 * HZ 是每秒时钟滴答数（通常 250 或 1000），所以
 *   jiffies + REFS * HZ  表示 REFS 秒后的 jiffies 值
 */
static struct timer_list tmr;

/* ─── 采样数据缓冲区 ─── */
/*
 * pv — previous value（上一轮采样值）
 * cv — current value（当前轮采样值）
 * rt — rate（计算出的每秒速率）
 *
 * 流程：tcb() 被定时器触发时，
 *   1. pv = cv（保存上一轮）
 *   2. cv = atomic64_read(&syscall_counts[i])（读取新值）
 *   3. rt[i] = (cv[i] - pv[i]) / REFS（计算每秒速率）
 */
static u64 pv[MAX_SYSCALL_COUNT];
static u64 cv[MAX_SYSCALL_COUNT];
static u64 rt[MAX_SYSCALL_COUNT];
static DEFINE_SPINLOCK(rt_lock);

/* ─── 系统调用名称表 ─── */
/* 只定义常见的，余下的显示为 "syscall[N]" */
static const char *nm[MAX_SYSCALL_COUNT];

static void fnm(void)
{
    memset((void *)nm, 0, sizeof(nm));
    nm[0]="read"; nm[1]="write"; nm[2]="open"; nm[3]="close";
    nm[9]="mmap"; nm[10]="mprotect"; nm[11]="munmap";
    nm[16]="ioctl"; nm[21]="access"; nm[22]="pipe";
    nm[23]="select"; nm[39]="getpid"; nm[56]="clone";
    nm[57]="fork"; nm[59]="execve"; nm[60]="exit";
    nm[61]="wait4"; nm[186]="gettid"; nm[202]="futex";
    nm[231]="exit_group"; nm[257]="openat";
    nm[548]="get_syscall_stats";
}

/**
 * tcb — timer callback（定时器回调函数）
 *
 * 每隔 REFS 秒被内核调用一次，执行采样和速率计算。
 * 计算完成后重设定时器，形成连续采样。
 */
static void tcb(struct timer_list *t)
{
    int i;
    unsigned long flags;

    (void)t;
    memcpy(pv, cv, sizeof(pv));
    for (i = 0; i < MAX_SYSCALL_COUNT; i++)
        cv[i] = (u64)atomic64_read(&syscall_counts[i]);

    spin_lock_irqsave(&rt_lock, flags);
    for (i = 0; i < MAX_SYSCALL_COUNT; i++) {
        u64 delta = cv[i] - pv[i];

        rt[i] = div_u64(delta, REFS);
    }
    spin_unlock_irqrestore(&rt_lock, flags);
    mod_timer(&tmr, jiffies + REFS * HZ);
}

/**
 * rd — /proc 文件读回调函数
 *
 * 用户执行 `cat /proc/syscall_activity` 时被调用。
 *
 * 策略：用 kmalloc 在堆上分配 PAGE_SIZE 输出缓冲区和速率快照，
 * 格式化后用 simple_read_from_buffer 拷贝到用户空间。
 * 不直接用栈上数组，避免内核栈溢出（16KB 限制）。
 */
static ssize_t rd(struct file *fp, char __user *b, size_t ln, loff_t *off)
{
    char *tmp;
    u64 *snapshot;
    int i, j, ti[TN] = {0};
    u64 tv[TN] = {0};
    size_t ps = 0;
    ssize_t ret;
    unsigned long flags;

    (void)fp;

    tmp = kmalloc(PAGE_SIZE, GFP_KERNEL);
    if (!tmp)
        return -ENOMEM;

    snapshot = kmalloc_array(MAX_SYSCALL_COUNT, sizeof(*snapshot), GFP_KERNEL);
    if (!snapshot) {
        kfree(tmp);
        return -ENOMEM;
    }

    spin_lock_irqsave(&rt_lock, flags);
    memcpy(snapshot, rt, sizeof(rt));
    spin_unlock_irqrestore(&rt_lock, flags);

    /* Top-N 插入排序：O(MAX_SYSCALL_COUNT * TN)。 */
    for (i = 0; i < MAX_SYSCALL_COUNT; i++) {
        for (j = 0; j < TN; j++) {
            if (snapshot[i] > tv[j]) {
                memmove(&tv[j+1], &tv[j], (TN-1-j)*sizeof(u64));
                memmove(&ti[j+1], &ti[j], (TN-1-j)*sizeof(int));
                tv[j] = snapshot[i]; ti[j] = i; break;
            }
        }
    }

    ps += scnprintf(tmp+ps, PAGE_SIZE-ps, "Syscall Monitor fys_module\n");
    ps += scnprintf(tmp+ps, PAGE_SIZE-ps, "Kernel %s\n", utsname()->release);
    ps += scnprintf(tmp+ps, PAGE_SIZE-ps, "Top %d calls/sec:\n\n", TN);

    for (i = 0; i < TN; i++) {
        if (tv[i] == 0) break;
        if (nm[ti[i]])
            ps += scnprintf(tmp+ps, PAGE_SIZE-ps,
                           " %2d. %s [%d] %llu/s\n",
                           i+1, nm[ti[i]], ti[i],
                           (unsigned long long)tv[i]);
        else
            ps += scnprintf(tmp+ps, PAGE_SIZE-ps,
                           " %2d. syscall[%d] %llu/s\n",
                           i+1, ti[i], (unsigned long long)tv[i]);
    }
    ps += scnprintf(tmp+ps, PAGE_SIZE-ps, "\nRefresh: %ds\n", REFS);

    ret = simple_read_from_buffer(b, ln, off, tmp, ps);
    kfree(snapshot);
    kfree(tmp);
    return ret;
}

static const struct proc_ops po = {
    .proc_read = rd
};

/**
 * ifn — 模块初始化函数
 *
 * insmod 时被调用。初始化名称表、读取初始采样、
 * 创建 /proc 条目、启动定时器。
 */
static int __init ifn(void)
{
    int i;
    pr_info("[fys_module] loading\n");
    fnm();
    for (i = 0; i < MAX_SYSCALL_COUNT; i++)
        cv[i] = pv[i] = (u64)atomic64_read(&syscall_counts[i]);

    pe = proc_create(PROCN, 0444, NULL, &po);
    if (!pe) return -ENOMEM;

    timer_setup(&tmr, tcb, 0);
    mod_timer(&tmr, jiffies + REFS * HZ);
    pr_info("[fys_module] ok\n");
    return 0;
}

/**
 * efn — 模块退出函数
 *
 * rmmod 时被调用。停止定时器、删除 /proc 条目。
 */
static void __exit efn(void)
{
    del_timer_sync(&tmr);
    proc_remove(pe);
    pr_info("[fys_module] unloaded\n");
}

module_init(ifn);
module_exit(efn);
