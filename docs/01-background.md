# 背景知识

> 为什么我们的项目要这样设计？在开始写代码之前，需要先理解一些基本概念。

---

## 一、程序的运行空间：用户态 vs 内核态

### 1.1 两套空间的概念

当我们写了一个普通的 C 程序（比如 `printf("hello")`），这个程序运行时处在**用户态**。当它调用 `printf` 时，实际执行的是 C 标准库（glibc）里的 `write()` 函数，而这个函数最终会执行一条特殊的 CPU 指令——`syscall`。

`syscall` 指令会让 CPU 从**用户态**切换到**内核态**，进入 Linux 内核执行。内核处理完请求后，再通过 `sysret` 指令回到用户态，程序继续执行。

```
用户程序（A）         内核（操作系统）          用户程序（A）
                     ┌──────────────────┐
 printf("hello") → │   syscall 指令      │ → 返回结果
                     │  write() 实现      │ → 继续执行
                     └──────────────────┘
     用户态                               用户态
         ↑__________________________________↑
                     ↓  syscall  ↑  sysret
                     内核态
```

### 1.2 为什么要分用户态和内核态？

想象没有这种区分的情况：一个网页浏览器的 BUG 可能让整个系统崩溃，因为任意程序都可以执行任意内核指令。

**用户态**是一个受限制的空间：程序只能访问自己的内存，不能直接操作硬件，不能读写其他程序的内存。**内核态**拥有最高权限，可以做任何事情。

这种分离的好处是：
- 普通程序崩溃 = 只崩溃自己，不会影响系统和其他程序
- 恶意程序无法直接破坏系统，必须通过内核同意

### 1.3 系统调用就是"请求内核帮忙的接口"

用户程序不能直接访问硬件、不能读写文件系统、不能创建进程——这些都需要内核来完成。**系统调用（syscall）**就是用户程序"请求内核帮忙"的接口。

每个系统调用有一个编号，比如：
- `read` = 文件读取
- `write` = 文件写入
- `open` = 打开文件
- `getpid` = 获取当前进程 ID

用户程序调用 `open("/dev/urandom", O_RDONLY)`，CPU 执行 `syscall` 指令，把请求送进内核，内核里的 `sys_open()` 函数执行实际的打开操作，然后返回。

---

## 二、系统调用是怎么被调用的？

### 2.1 从源码到执行的全过程

以 `open()` 系统调用为例：

```
1. 应用程序（用户代码）
   fd = open("/etc/passwd", O_RDONLY);

   ↓ 编译
   glibc（标准C库）把上面这行代码翻译成：
   mov rax, 2      ← 2 是 open 的系统调用号
   mov rdi, "/etc/passwd"  ← 第一个参数
   mov rsi, O_RDONLY       ← 第二个参数
   syscall          ← CPU 指令，触发用户态→内核态切换

   ↓ 内核接收，do_syscall_64()
   kernel: do_syscall_64()
       unr = rax;  ← 取出系统调用号 2
       if (unr < NR_syscalls)
           sys_call_table[unr]();  ← 调用 sys_open()

   ↓ 返回
   sysret 指令返回用户态，rax 里是返回值（文件描述符 fd）
```

### 2.2 do_syscall_64() 是总调度室

在 Linux 内核里，`do_syscall_64()` 是 x86_64 架构所有系统调用的总入口。它在 `arch/x86/entry/common.c` 文件里。

它在 Linux 6.12.22 中的真实签名和核心顺序（教学示意，省略了 trace/audit 等分支）大致是这样：

```c
/* 教学示意，对应 linux-6.12.22 do_syscall_64() 的真实形态 */
__visible noinstr bool do_syscall_64(struct pt_regs *regs, int nr)
{
    instrumentation_begin();

    /* 本项目新增：原子计数（详见 docs/03） */
    if (nr >= 0 && nr < MAX_SYSCALL_COUNT)
        atomic64_inc(&syscall_counts[nr]);

    if (!do_syscall_x64(regs, nr) &&
        !do_syscall_x32(regs, nr) && nr != -1) {
        /* 无效的调用号，仍要走一遍系统调用出口 */
        regs->ax = __x64_sys_ni_syscall(regs);
    }

    instrumentation_end();
    return true;
}
```

> 6.12.22 已经不再使用 `unr = regs->ax; if (likely(unr < NR_syscalls)) ops = *sys_call_table(regs, unr);` 这种写法；分发是通过 `do_syscall_x64()` / `do_syscall_x32()` 完成的。`syscall_enter_from_user_mode()` 在 entry 路径中由 `entry_64.S` 调用，不在 `do_syscall_64()` 的函数体里。

所有的 syscall 都经过这里——所以在这里加一行计数代码，就能统计**所有**系统调用。

### 2.3 系统调用表（sys_call_table）

内核维护一个函数指针数组，叫做**系统调用表**。这个表的索引就是系统调用号：

```c
// 伪代码，实际是内核内部数据结构
sys_call_table[0] = sys_read;     /* 调用号 0 = read */
sys_call_table[1] = sys_write;    /* 调用号 1 = write */
sys_call_table[2] = sys_open;     /* 调用号 2 = open */
sys_call_table[3] = sys_close;    /* 调用号 3 = close */
...
sys_call_table[548] = sys_get_syscall_stats;  /* 我们加的 #548 */
```

表里每个位置存放的是**函数指针**——也就是内核里对应系统调用的实现函数。

---

## 三、内核模块是什么？

### 3.1 可以动态加载的代码

内核模块（Kernel Module）是一种可以被**动态加载到运行中的内核里**的代码。我们写完一个 `.ko` 文件，执行 `insmod fys_module.ko`，它就立刻成为内核的一部分，拥有和内核原生代码一样的权限。

这和用户程序完全不同：
- 用户程序运行在用户态，受 CPU 权限限制
- 内核模块运行在内核态，拥有最高权限，可以做任何事情

### 3.2 为什么需要内核模块？

我们需要一个内核模块来**实时采样计数并计算速率**，原因如下：

1. **定时器**：`setitimer()` 在用户态不能精确工作（精度差，且会被信号中断）。内核模块可以使用 `timer_setup()` 创建基于 jiffies 的高精度定时器。

2. **持续运行**：用户程序运行完就退出了。内核模块可以一直留在内核里，每隔 3 秒采样一次。

3. **访问内核数据**：用户程序无法直接读取内核里的 `syscall_counts[]` 数组（受内存保护限制）。内核模块运行在内核态，可以直接访问。

4. **/proc 接口**：创建 `/proc/syscall_activity` 这样的虚拟文件，只有内核模块做得到。

### 3.3 内核模块的基本结构

```c
/* 头文件 */
#include <linux/init.h>     /* module_init / module_exit */
#include <linux/module.h>    /* MODULE_* 宏 */

/* 许可证声明（必须）*/
MODULE_LICENSE("GPL"); /*GNU General Public License（GNU 通用公共许可证）*/

/* 作者和描述信息 */
MODULE_AUTHOR("F Y S");
MODULE_DESCRIPTION("Syscall Monitor");

/* 初始化函数：insmod 时执行 */
static int __init ifn(void)
{
    /* 创建 /proc 条目、启动定时器等 */
    return 0;
}

/* 退出函数：rmmod 时执行 */
static void __init efn(void)
{
    /* 清理定时器、删除 /proc 条目等 */
}

/* 注册入口和出口 */
module_init(ifn);
module_exit(efn);
```

### 3.4 模块和内核的版本耦合

⚠️ **重要**：内核模块和运行中的内核版本必须完全匹配。如果内核版本是 6.12.22fys，那模块也必须针对这个版本的内核来编译。

这就是为什么我们要在修改内核源码之后重新编译模块。

---

## 四、为什么需要"新建系统调用"？

### 4.1 计数在 kernel/sys.c，为什么用户程序能访问？

我们在 `kernel/sys.c` 里定义了 `atomic64_t syscall_counts[MAX_SYSCALL_COUNT]`。但用户程序不能直接访问内核的内存——即使你知道 `syscall_counts` 的地址，内核也不允许你读。

想让用户程序看到这些计数，**唯一的方式是创建一个系统调用**，把内核的数据拷贝到用户空间来。

这就是为什么我们要：
1. 在 `syscall_64.tbl` 里注册一个新的系统调用号 548
2. 在 `kernel/sys.c` 里实现它的处理函数
3. 用户程序通过 `syscall(548, ...)` 来获取数据

### 4.2 为什么选 548 这个编号？

Linux 6.12.22 的 `syscall_64.tbl` 末尾明确写着：

```
# This is the end of the legacy x32 range.  Numbers 548 and above are
# not special and are not to be used for x32-specific syscalls.
```

也就是说 547 是该版本 x32 区间的最后一个编号，548 及以上不再为 x32 保留。本项目选 548 是因为它是该版本第一个可用的非 x32 高位编号。其他内核版本仍必须重新检查调用表，不能假设 548 永远空闲。

---

## 五、数据的流向

```
【用户程序调用 open()】
         │
         │  syscall 指令（用户态 → 内核态）
         ↓
【do_syscall_64()】
  atomic64_inc(&syscall_counts[2]);  ← read 调用号是 0，open 是 2
         │
         │  查找 sys_call_table[2]，调用 sys_open()
         ↓
【sys_open() 执行完成，返回用户态】
         │
         │  sysret 指令（内核态 → 用户态）
         ↓
【用户程序拿到返回值】

---

【fys_module 内核模块的定时器每 3 秒触发一次】
         │
         │  atomic64_read(&syscall_counts[i]) 读取所有计数
         │  计算 (当前值 - 上次值) / 3 = 每秒速率
         │
         ↓
【cat /proc/syscall_activity】
         │
         │  simple_read_from_buffer() 把 Top 10 数据拷贝到用户空间
         ↓
【终端显示排行榜】
```

---

## 六、相关技术一览

| 技术 | 用途 | 在本项目中哪里用到 |
|------|------|------------------|
| **atomic64_t** | 64 位原子变量，多核并行时计数不会丢失 | `syscall_counts[i]` 的类型 |
| **atomic64_inc()** | 64 位原子递增 | `do_syscall_64()` 计数 |
| **atomic64_read()** | 读取 64 位原子变量 | 模块采样时读取计数 |
| **SYSCALL_DEFINE2** | 定义一个两个参数的系统调用 | `get_syscall_stats` 实现 |
| **EXPORT_SYMBOL_GPL** | 只向 GPL 模块导出内核符号 | `syscall_counts` 导出 |
| **proc_create()** | 创建 /proc 虚拟文件 | 模块的 /proc/syscall_activity |
| **timer_setup()** | 初始化内核定时器 | 模块的 3 秒采样定时器 |
| **copy_to_user()** | 安全地将内核数据拷贝到用户空间 | 自定义系统调用 |
| **simple_read_from_buffer()** | 按读取长度和偏移复制内核缓冲区 | `/proc` 读函数 |
| **kmalloc()** | 内核堆内存分配（替代栈上分配大数组） | /proc 读函数的缓冲区分配 |

---

## 七、继续阅读

- [项目需求与设计目标 →](02-requirements.md)
- [内核修改详解 →](03-kernel-modifications.md)
