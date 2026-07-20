/* SPDX-License-Identifier: GPL-2.0 */
/**
 * include/linux/syscall_stats.h
 * ==============================
 *
 * 【文件作用】
 *   这是一个新建的内核头文件，用于在内核多个源文件之间共享
 *   系统调用计数器数组的声明。没有这个头文件，其他 .c 文件
 *   就不知道有这样一个全局数组存在，编译器会报 "undefined symbol"。
 *
 * 【在项目中的位置】
 *   内核源码树：linux-6.12.22/include/linux/syscall_stats.h
 *   应用完整补丁（linux-6.12.22-syscall-stats.patch）后会自动创建；
 *   本文件与补丁生成的头文件预处理指令完全等价，仅补入中文教学注释。
 *
 * 【为什么需要这个文件】
 *   Linux 内核是一个庞大的多人协作项目，数万个 .c 文件不可能
 *   全部写在一起。靠头文件来声明"这个东西存在"，靠 .c 文件来
 *   定义"这个东西是什么"。这里 syscall_counts 的定义放在
 *   kernel/sys.c 里，但需要被 arch/x86/entry/common.c 引用，
 *   所以需要一个头文件来做跨文件的声明。
 *
 * 【防重复包含机制】
 *   #ifndef _LINUX_SYSCALL_STATS_H / #define / ... / #endif
 *   这套组合拳的作用是：即使同一个头文件被同一个 .c 文件
 *   include 多次，编译器也只会处理一次内容。原理是第一次
 *   包含会定义 _LINUX_SYSCALL_STATS_H，第二次进来时
 *   #ifndef 条件不满足，直接跳到 #endif 外面。
 *
 * 【atomic64_t 的意义】
 *   atomic64_t 是 Linux 内核提供的一种 64 位原子类型。在多核 CPU 上，
 *   多个处理器可能同时执行系统调用。如果用普通的 int，
 *   "计数 +1" 需要三条指令：读寄存器 → 加1 → 写回。
 *   两个 CPU 同时读到 N，各自算 N+1，写回的都是 N+1，
 *   正确答案应该是 N+2，但实际只增加了1次——这就是 "竞争条件"。
 *   atomic64_inc() 保证递增不会丢失，同时避免 32 位计数器在高频
 *   系统调用场景中过早回绕。
 *
 *   本类型由 <linux/atomic.h> 引入，无需额外的 <linux/types.h>。
 */

#ifndef _LINUX_SYSCALL_STATS_H
#define _LINUX_SYSCALL_STATS_H

#include <linux/atomic.h>

/**
 * MAX_SYSCALL_COUNT — 计数器数组的长度
 *
 * Linux 6.12.22 的原生 x86_64 调用使用低编号区间；本项目新增的
 * get_syscall_stats 使用 548 号，因此数组必须至少覆盖索引 548。
 * 取 1024 可以完整覆盖 syscall_64.tbl 允许的本地编号区间 0~1023。
 */
#define MAX_SYSCALL_COUNT 1024

/**
 * syscall_counts — 系统调用计数器数组
 *
 * extern 关键字告诉编译器："这个变量在别的地方定义了，
 * 先别给我分配空间，链接的时候再去外面找"。
 *
 * 具体定义在 kernel/sys.c：
 *   atomic64_t syscall_counts[MAX_SYSCALL_COUNT];
 *
 * common.c 里用 atomic64_inc() 每次 syscall 触发时 +1，
 * fys_module 里用 atomic64_read() 读取计数值。
 */
extern atomic64_t syscall_counts[MAX_SYSCALL_COUNT];

#endif /* _LINUX_SYSCALL_STATS_H */
