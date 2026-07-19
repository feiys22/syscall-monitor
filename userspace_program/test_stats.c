/**
 * test_stats.c — 用户空间测试程序
 * ================================
 *
 * 【文件作用】
 *   这个程序用于验证我们添加的 #548 get_syscall_stats 系统调用
 *   是否工作正常。它调用 syscall(548)，把内核返回的计数数组
 *   打印到终端上。
 *
 * 【编译方法】
 *   gcc -o test_stats test_stats.c
 *
 * 【运行方法】
 *   ./test_stats
 *
 * 【程序流程】
 *   1. 定义一个 1024 长度的 64 位整型数组 counts
 *   2. 调用 syscall(548, counts, 1024)
 *        参数1 = 548          （我们注册的系统调用号）
 *        参数2 = counts 数组地址（内核会把计数写到这里）
 *        参数3 = 1024         （告诉内核数组有多大）
 *      返回值 = 成功写入的计数个数，负数表示错误
 *   3. 打印前 15 个系统调用的计数值
 *
 * 【输出示例】
 *   Got 1024 syscall entries:
 *     syscall   0: 12847 times    ← read，累计开机以来被调用了 12847 次
 *     syscall   1: 9352 times     ← write
 *     syscall   2: 1248 times      ← open
 *     syscall   3: 1191 times      ← close
 *     ...
 */

#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <unistd.h>
#include <sys/syscall.h>

#define GET_SYSCALL_STATS_NR 548
#define MAX_SYSCALL_COUNT 1024

/*
 * syscall() 的函数原型：
 *   long syscall(long number, ...);
 * number 是系统调用号，后面的 ... 是可变参数，依次是各参数值。
 *
 * #548 get_syscall_stats 需要两个参数：
 *   param1: uint64_t *counts     → 用户传进来的数组地址
 *   param2: int max_nr           → 数组长度
 *
 * 完整调用形式：
 *   long nr = syscall(GET_SYSCALL_STATS_NR, counts, MAX_SYSCALL_COUNT);
 */

int main(void)
{
    uint64_t counts[MAX_SYSCALL_COUNT] = {0};
    long nr;

    /*
     * 调用 #548 get_syscall_stats
     * 传入 counts 数组和长度 MAX_SYSCALL_COUNT
     * 返回值 > 0 表示成功，返回值 < 0 表示错误
     */
    nr = syscall(GET_SYSCALL_STATS_NR, counts, MAX_SYSCALL_COUNT);

    if (nr < 0) {
        /* syscall 返回负数通常是错误码 */
        perror("get_syscall_stats failed");
        return 1;
    }

    printf("Got %ld syscall entries:\n", nr);
    printf("\n  System Call Counts (from boot):\n\n");

    /* 只打印前 15 个，帮助理解输出 */
    for (long i = 0; i < nr && i < 15; i++) {
        /*
         * %3ld 表示占 3 个字符宽度的 long 整数，不足用空格左补
         * 这让输出对齐更美观
         */
        printf("  syscall %3ld: %" PRIu64 " times\n", i, counts[i]);
    }

    printf("\n  ... (showing first 15 only, total %ld entries)\n", nr);
    return 0;
}
