# 内核模块开发详解

> `fys_module` 每 3 秒采样一次系统调用累计计数，计算调用速率，并通过
> `/proc/syscall_activity` 输出 Top 10。完整实现以
> [`kernel_module/fys_module.c`](../kernel_module/fys_module.c) 为准；本文不复制整份源码，避免文档与实现漂移。

## 一、运行前提

- 运行内核必须已经应用本项目修改；
- 内核构建目录中必须包含 `include/linux/syscall_stats.h`；
- `syscall_counts` 必须通过 `EXPORT_SYMBOL_GPL()` 导出；
- 模块必须使用 `MODULE_LICENSE("GPL")`。

如果条件不满足，`insmod` 通常会报告 `Unknown symbol syscall_counts`。

## 二、数据结构

```c
#include <linux/syscall_stats.h>

#define REFS 3
#define TN   10

static u64 pv[MAX_SYSCALL_COUNT];
static u64 cv[MAX_SYSCALL_COUNT];
static u64 rt[MAX_SYSCALL_COUNT];
static DEFINE_SPINLOCK(rt_lock);
```

- `pv`：上一轮累计值；
- `cv`：当前累计值；
- `rt`：两轮差值除以采样间隔后的每秒速率；
- `rt_lock`：保护定时器写入和 `/proc` 读取之间的并发访问。

`MAX_SYSCALL_COUNT` 由公共头文件统一定义为 1024，模块不再维护另一份常量，避免内核与模块的数组类型或长度不一致。

## 三、定时采样

定时器回调执行以下步骤：

1. 保存上一轮累计值；
2. 通过 `atomic64_read()` 读取最新累计值；
3. 在自旋锁保护下更新 `rt`；
4. 使用 `mod_timer()` 安排下一次采样。

速率使用无符号差值计算，即使 64 位计数器极长时间运行后回绕，模运算仍能得到这一采样周期内的增量。

## 四、`/proc` 读取路径

读取函数不会直接遍历正在被定时器修改的 `rt`。它先分配快照数组，在自旋锁保护下复制 `rt`，释放锁后再执行 Top-N 排序和字符串格式化。

最终通过：

```c
simple_read_from_buffer(user_buf, count, ppos, kernel_buf, available);
```

完成复制。这个辅助函数会正确处理用户请求长度和文件偏移，避免原实现无条件复制完整输出造成的越界风险。

输出中的内核版本通过 `utsname()->release` 在运行时读取，不再硬编码课程实验中的版本字符串。

## 五、Top-N 排序

模块只维护 10 个候选位置。遍历 1024 个速率时，将当前值插入已排序的 Top 10 数组：

```text
时间复杂度：O(MAX_SYSCALL_COUNT × TN)
比较规模：1024 × 10
```

这个规模对 3 秒一次的教学监控足够小，不需要引入更复杂的数据结构。

## 六、编译与加载

```bash
cd kernel_module
make
sudo insmod fys_module.ko
sleep 3
cat /proc/syscall_activity
sudo rmmod fys_module
```

若需要针对另一棵内核源码构建：

```bash
make KDIR=/path/to/linux-6.12.22
```

Makefile 使用 `$(CURDIR)` 而不是依赖 shell 的 `PWD` 环境变量。

## 七、验证清单

```bash
uname -r
sudo grep syscall_counts /proc/kallsyms
sudo dmesg | tail -20
cat /proc/syscall_activity
```

至少验证：

- 模块可以加载和卸载；
- 连续多次、不同缓冲区长度读取 `/proc` 不报错；
- 启动高 I/O 或多线程负载后排行榜发生变化；
- 卸载时定时器已经通过 `del_timer_sync()` 停止；
- `dmesg` 中没有 warning、oops 或越界信息。

## 八、项目边界

本模块通过修改系统调用入口来做教学实验，每次系统调用都会增加一次原子操作。它适合解释系统调用分发、内核符号导出、定时器和 `/proc` 接口，不应直接视为生产级监控方案。生产环境通常优先考虑 tracepoint、perf 或 eBPF 等可观测机制。
