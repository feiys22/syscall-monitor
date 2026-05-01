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
 *   sudo ./test_stats
 *   （需要 sudo 是因为我们的自定义内核可能对某些操作有权限要求，
 *    普通用户也可以尝试运行）
 *
 * 【程序流程】
 *   1. 定义一个 512 长度的整型数组 counts，全部初始化为 0
 *   2. 调用 syscall(548, counts, 512)
 *        参数1 = 548          （我们注册的系统调用号）
 *        参数2 = counts 数组地址（内核会把计数写到这里）
 *        参数3 = 512          （告诉内核数组有多大）
 *      返回值 = 成功写入的计数个数，负数表示错误
 *   3. 打印前 15 个系统调用的计数值
 *
 * 【输出示例】
 *   Got 512 syscall entries:
 *     syscall   0: 12847 times    ← read，累计开机以来被调用了 12847 次
 *     syscall   1: 9352 times     ← write
 *     syscall   2: 1248 times      ← open
 *     syscall   3: 1191 times      ← close
 *     ...
 */

#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>

/*
 * syscall() 的函数原型：
 *   long syscall(int number, ...);
 * number 是系统调用号，后面的 ... 是可变参数，依次是各参数值。
 *
 * #548 get_syscall_stats 需要两个参数：
 *   param1: int __user *counts   → 用户传进来的数组地址
 *   param2: int max_nr           → 数组长度
 *
 * 完整调用形式：
 *   long nr = syscall(548, counts, 512);
 */

int main(void)
{
    int counts[512] = {0};   /* 存放结果的数组，全部初始化为 0 */
    int nr;                   /* syscall 返回值：实际写入的计数个数 */

    /*
     * 调用 #548 get_syscall_stats
     * 传入 counts 数组和长度 512
     * 返回值 > 0 表示成功，返回值 < 0 表示错误
     */
    nr = syscall(548, counts, 512);

    if (nr < 0) {
        /* syscall 返回负数通常是错误码 */
        perror("syscall(548) failed");
        return 1;
    }

    printf("Got %d syscall entries:\n", nr);
    printf("\n  System Call Counts (from boot):\n\n");

    /* 只打印前 15 个，帮助理解输出 */
    for (int i = 0; i < 15; i++) {
        /*
         * %3d 表示占 3 个字符宽度的整数，不足用空格左补
         * 这让输出对齐更美观
         */
        printf("  syscall %3d: %d times\n", i, counts[i]);
    }

    printf("\n  ... (showing first 15 only, total %d entries)\n", nr);
    return 0;
}
