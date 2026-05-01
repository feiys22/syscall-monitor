# 用户空间测试程序

> test_stats.c 是一个简单的用户程序，用来验证我们的 #548 get_syscall_stats 系统调用是否工作正常。

---

## 一、程序源码

```c
#include <stdio.h>
#include <unistd.h>       /* syscall() 的原型 */
#include <sys/syscall.h>  /* SYS_getsyscall_stats 宏（值为 548）*/

int main(void)
{
    int counts[512] = {0};  /* 存放结果的数组 */
    int nr;                  /* syscall 返回值 */

    /* 调用 #548 get_syscall_stats 系统调用
     * 参数1：counts 数组地址（内核把结果写到这里）
     * 参数2：数组长度 512
     * 返回值：成功写入的计数个数，负数表示错误
     */
    nr = syscall(548, counts, 512);

    if (nr < 0) {
        perror("syscall(548) failed");
        return 1;
    }

    printf("Got %d syscall entries:\n", nr);
    printf("\n  System Call Counts (from boot):\n\n");

    /* 只打印前 15 个，方便查看 */
    for (int i = 0; i < 15; i++) {
        printf("  syscall %3d: %d times\n", i, counts[i]);
    }

    printf("\n  ... (showing first 15 of %d total entries)\n", nr);
    return 0;
}
```

---

## 二、逐行解析

### 2.1 为什么需要这些头文件？

```c
#include <stdio.h>        /* printf, perror */
#include <unistd.h>       /* syscall() 函数声明 */
#include <sys/syscall.h>  /* SYS_getsyscall_stats = 548 */
```

`syscall()` 是一个标准 C 库函数（glibc 提供），不是系统调用本身。它封装了发起系统调用的 CPU 指令（x86 上是 `syscall` 指令）。

### 2.2 为什么用 `syscall(548, ...)` 而不是直接调用函数？

Linux 没有提供标准库函数来调用 `get_syscall_stats`。我们只能通过 `syscall()` 通用接口来发起调用：

```c
long syscall(long number, ...);
/* number = 系统调用号 */
/* ... = 可变参数，依次是系统调用的各参数 */
```

### 2.3 返回值处理

```c
nr = syscall(548, counts, 512);

if (nr < 0) {
    perror("syscall(548) failed");
    return 1;
}
```

系统调用返回负数表示错误（Linux 错误码约定）。`perror()` 会把负数错误码翻译成人类可读的消息并打印。

### 2.4 打印格式

```c
printf("  syscall %3d: %d times\n", i, counts[i]);
/* %3d：整数占 3 个字符宽度，不足用空格补 */
```

---

## 三、编译和运行

### 3.1 编译

```bash
gcc -o test_stats test_stats.c
```

### 3.2 运行

```bash
sudo ./test_stats   # 需要 sudo 因为涉及内核数据读取
```

### 3.3 预期输出

```
Got 512 syscall entries:

  System Call Counts (from boot):

  syscall   0: 1247 times    ← read
  syscall   1: 938 times     ← write
  syscall   2: 124 times     ← open
  syscall   3: 118 times     ← close
  syscall   4: 0 times        ← 
  syscall   5: 0 times        ← 
  ...
  syscall  39: 312 times     ← getpid
  syscall  60: 2 times       ← exit
  ...

  ... (showing first 15 of 512 total entries)
```

---

## 四、syscall() 的返回值约定

| 返回值 | 含义 |
|--------|------|
| `> 0` | 成功，返回实际写入的计数个数 |
| `-1` | 错误，`errno` 被设置为具体错误码 |
| `< -1` | 其他系统调用可能有不同的返回值约定 |

在我们的实现里，`sys_get_syscall_stats` 返回：
- `nr`（正数）= 成功，返回实际写入的计数个数
- `-EFAULT`（负数）= 拷贝数据到用户空间时发现非法地址

---

## 五、进阶：用 getopt 处理命令行参数

（可选）如果想让程序支持命令行参数（比如指定显示多少个条目）：

```c
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>

int main(int argc, char *argv[])
{
    int max = 512;
    int opt;

    /* 解析 -n 参数，如：./test_stats -n 20 */
    while ((opt = getopt(argc, argv, "n:")) != -1) {
        switch (opt) {
            case 'n':
                max = atoi(optarg);
                break;
            default:
                fprintf(stderr, "Usage: %s [-n count]\n", argv[0]);
                return 1;
        }
    }

    int counts[512] = {0};
    int nr = syscall(548, counts, max);

    if (nr < 0) { perror("syscall(548) failed"); return 1; }

    for (int i = 0; i < nr; i++) {
        if (counts[i] > 0)
            printf("syscall %3d: %d times\n", i, counts[i]);
    }
    return 0;
}
```

---

## 六、继续阅读

- [常见问题与调试 →](07-faq.md)
