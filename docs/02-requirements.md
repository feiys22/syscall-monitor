# 项目需求与设计目标

> 这个项目要做什么？为什么要这样做？最终要达到什么效果？

---

## 一、项目背景

### 1.1 一个朴素的愿望：我想知道 Linux 系统里谁最忙

每时每刻，Linux 系统里成千上万的程序在运行。它们通过**系统调用**向内核请求服务——读文件、写文件、创建进程、读写网络等。

如果我们能统计**每个系统调用被触发了多少次**，就能知道：
- 系统里最频繁的操作是什么（`read`、`write`、`getpid`？）
- 哪些操作占用了最多的系统资源
- 程序的 I/O 模式是怎样的（读多还是写多？）
- 系统中哪些进程最活跃

### 1.2 课程项目的要求

这门课（操作系统/系统程序设计）的项目要求是：
- 在 Linux 内核层面添加一个**系统调用计数器**
- 设计并实现一个**自定义系统调用**，将计数暴露给用户空间
- 写一个**内核模块**，实时监控并展示系统调用活动

---

## 二、功能需求

### 2.1 核心功能（必须实现）

#### F1：系统调用计数

**需求描述**：在 Linux 内核的 `do_syscall_64()` 函数中，对每个触发的系统调用做计数。

**技术选型**：
- 使用 `atomic64_t` 类型的数组 `syscall_counts[MAX_SYSCALL_COUNT]`
- 调用 `atomic64_inc(&syscall_counts[nr])` 对调用号 `nr` 对应的计数器 +1
- `atomic` 操作保证在多核 CPU 并行执行时，计数不会出错（不会出现"两个 CPU 同时 +1，结果只加了 1"的情况）

**预期效果**：
- 系统开机以来，每个系统调用被触发了多少次，都有记录
- 数值存储在内核内存中，重启后清零

#### F2：新建系统调用 get_syscall_stats

**需求描述**：创建一个新的系统调用 `get_syscall_stats`，允许用户程序获取完整的计数数组。

**接口设计**：
```c
long syscall(548, uint64_t *counts, int max_nr);
/*
 * @counts：用户空间的整型数组，内核把计数结果写到这里
 * @max_nr：用户传入的数组长度（告诉内核最多写多少，防止越界）
 * 返回值：成功返回实际写入的计数个数，负数表示错误
 */
```

**预期效果**：
- 用户程序调用 `syscall(548, counts, 1024)` 后，`counts` 数组里包含编号 0~1023 的 64 位计数值

#### F3：内核模块实时监控

**需求描述**：编写一个内核模块，通过 `/proc/syscall_activity` 输出系统调用的实时 Top 10 排行榜（按每秒调用次数排序）。

**使用方式**：
```bash
sudo insmod fys_module.ko          # 加载模块
cat /proc/syscall_activity         # 查看实时监控
sudo rmmod fys_module              # 卸载模块
```

**预期效果**（模块运行时会调用 `utsname()->release` 读取当前内核版本，因此第二行会随构建时的 `LOCALVERSION` 变化）：
```
Syscall Monitor fys_module
Kernel <runtime-release>          ← 由 utsname()->release 读取
Top 10 calls/sec:

 1. getpid [39] 52/s
 2. read [0] 38/s
 3. write [1] 35/s
 4. futex [202] 24/s
 ...
Refresh: 3s
```

### 2.2 非功能需求

| 需求 | 说明 |
|------|------|
| **正确性** | 计数必须准确，atomic 操作保证多核正确性 |
| **低开销** | 计数逻辑必须快，不能让系统调用变慢很多 |
| **稳定性** | 内核模块不能引起系统崩溃，资源必须正确释放 |
| **可观测性** | /proc 输出每 3 秒刷新一次，持续可观测 |
| **可卸载** | `rmmod` 必须干净删除所有资源，不能泄漏 |

---

## 三、系统架构设计

### 3.1 整体架构

```
┌─────────────────────────────────────────────────────────┐
│                    Linux 内核                           │
│                                                         │
│   用户程序 ──syscall(548)──→ do_syscall_64()           │
│                                       │                 │
│                                   atomic64_inc()        │
│                                       │                 │
│                              syscall_counts[nr]++      │
│                                       │                 │
│   sys_get_syscall_stats() ← 用户程序可以调用这个        │
│   把计数数组拷贝到用户空间                              │
│                                                         │
│   fys_module 内核模块                                   │
│     定时器每 3 秒采样一次                               │
│     计算速率，写入 /proc/syscall_activity                │
└─────────────────────────────────────────────────────────┘
```

### 3.2 数据流

```
计时器触发（每3秒）
         │
         ↓
  从 syscall_counts[] 读取全部 1024 个计数 → cv[] 缓冲区
         │
         ↓
  cv[] - pv[]（上次值） = 增量
         │
         ↓
  增量 / 3 = 每秒速率 → rt[] 缓冲区
         │
         ↓
  pv[] = cv[]（保存当前值，下次用）
         │
         ↓
  用户 cat /proc/syscall_activity
         │
         ↓
  从 rt[] 取 Top 10（插入排序）
         │
         ↓
  格式化输出 → simple_read_from_buffer → 终端
```

### 3.3 关键设计决策

#### 为什么用 `atomic64_t` 而不是普通整数？

假设有两个 CPU 核心同时执行到 `do_syscall_64()`，恰好都是对同一个系统调用号计数：

```
普通 int 的情况（错误）：
  CPU A: 读取 counts[nr] = 100      ← 读取
  CPU B: 读取 counts[nr] = 100      ← 读取（A 还没写回去）
  CPU A: 加 1，100+1=101，写回去     ← 写入
  CPU B: 加 1，100+1=101，写回去     ← 写入（覆盖了 A 的结果！）
  结果：101，应该是 102 ❌

atomic64_t 的情况（正确）：
  CPU A: LOCK INC [counts[nr]]     ← 原子递增，总线锁住
  CPU B: 等待（A 的操作完成）
  CPU B: LOCK INC [counts[nr]]
  结果：102 ✓
```

#### 为什么用 kmalloc 而不是栈上数组？

内核栈空间只有约 16KB。如果在 `rd()` 函数里声明 `char buf[8192]`，编译器会报警告；如果声明 `char buf[65536]`，可能触发构建失败。

`kmalloc()` 在堆上分配，不占用栈空间，可以分配任意大小。

#### 为什么用定时器（timer）而不是 schedule_timeout()？

用户程序的 `sleep()` 在进程睡眠时工作，不会打扰其他进程。内核模块的定时器基于 jiffies 时钟中断，精度高（毫秒级），不受进程调度影响，更适合内核环境。

---

## 四、文件清单

| 文件 | 类型 | 作用 |
|------|------|------|
| `syscall_stats.h` | 内核头文件（新建） | 共享 `syscall_counts` 声明 |
| `syscall_64.tbl.patch` | 内核源码补丁 | 注册 #548 系统调用 |
| `common.c.patch` | 内核源码补丁 | 在 `do_syscall_64()` 拦截计数 |
| `sys.c.patch` | 内核源码补丁 | 实现计数数组 + `get_syscall_stats` |
| `test_stats.c` | 用户程序 | 调用 `syscall(548)` 验证功能 |
| `fys_module.c` | 内核模块 | 实时监控 + /proc 输出 |
| `Makefile`（模块用） | 编译配置 | 编译 fys_module.ko |

---

## 五、测试验证计划

| 测试 | 验证方法 | 预期结果 |
|------|---------|---------|
| 内核编译成功 | `make -j$(nproc)` 无报错 | 新内核安装后能正常启动 |
| 系统调用注册 | 重启后 `cat /proc/kallsyms \| grep get_syscall_stats` | 能看到 `sys_get_syscall_stats` 的地址 |
| 计数功能正常 | 运行 `test_stats`，再运行几次 `ls`、`cat` 等命令，再次运行 `test_stats` | 计数增长了 |
| 内核模块加载 | `sudo insmod fys_module.ko && dmesg \| tail` | 显示 "[fys_module] ok" |
| /proc 读取 | `cat /proc/syscall_activity` | 显示 Top 10 排行榜 |
| 内核模块卸载 | `sudo rmmod fys_module && dmesg \| tail` | 显示 "[fys_module] unloaded" |
| 模块再次加载 | 再次 `sudo insmod fys_module.ko` | 成功加载，无报错 |

---

## 六、继续阅读

- [内核修改详解 →](03-kernel-modifications.md)
- [内核编译与安装流程 →](04-build-and-install.md)
