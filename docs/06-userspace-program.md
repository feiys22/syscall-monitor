# 用户空间测试程序

> [`test_stats.c`](../userspace_program/test_stats.c) 用于验证 #548
> `get_syscall_stats` 的 ABI、参数校验和返回数据。

## 一、接口约定

```c
#define GET_SYSCALL_STATS_NR 548
#define MAX_SYSCALL_COUNT 1024

uint64_t counts[MAX_SYSCALL_COUNT] = {0};
long nr = syscall(GET_SYSCALL_STATS_NR, counts, MAX_SYSCALL_COUNT);
```

- `counts` 必须是可写的用户空间 `uint64_t` 数组；
- `max_nr` 必须大于 0；
- 内核最多复制 `MAX_SYSCALL_COUNT` 个条目；
- 成功时返回实际写入条目数；
- 失败时 glibc 的 `syscall()` 返回 `-1` 并设置 `errno`。

常见错误：

| `errno` | 含义 |
|---|---|
| `ENOSYS` | 当前运行内核没有注册 #548 |
| `EINVAL` | `max_nr <= 0` |
| `EFAULT` | `counts` 不是合法可写地址 |
| `ENOMEM` | 内核无法分配快照缓冲区 |

## 二、为什么使用 64 位数组

系统调用可能在短时间内被大量触发。用户程序必须使用 `uint64_t`，与内核的 `atomic64_t` ABI 对齐；继续使用原来的 `int[512]` 会同时产生范围不足和元素宽度不匹配的问题。

## 三、编译

```bash
gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -Werror \
    -o test_stats userspace_program/test_stats.c
```

`_GNU_SOURCE` 用于暴露 glibc 的 `syscall()` 声明。启用警告并视为错误，可以及时发现格式化字符串和类型不一致。

## 四、运行

```bash
./test_stats
```

该系统调用只读取统计值，没有设计为特权接口，因此正常情况下不需要 `sudo`。如果普通用户失败而 `sudo` 成功，应检查实际运行的内核代码是否额外加入了权限控制。

预期输出结构：

```text
Got 1024 syscall entries:

  System Call Counts (from boot):

  syscall   0: 1247 times
  syscall   1: 938 times
  ...
```

## 五、建议的边界测试

在虚拟机中可额外编写小测试验证：

1. `max_nr = 1`：只返回一个条目；
2. `max_nr = 1024`：返回完整数组；
3. `max_nr > 1024`：返回值仍不超过 1024；
4. `max_nr = 0` 或负数：返回 `EINVAL`；
5. 空指针：返回 `EFAULT`；
6. 连续调用两次：第二次快照中的 #548 计数应不小于第一次。

以上测试需要在已应用本项目补丁并重启后的自定义内核中执行。
