# 内核修改详解

> 内核源码需要改哪几个文件？每处修改的原理是什么？

---

## 一、修改概览

我们需要在内核源码里做 **4 处修改**，涉及 **3 个文件**：

```
linux-6.12.22/
├── include/linux/syscall_stats.h   ← 【新建】头文件
│
├── arch/x86/entry/common.c        ← 【修改1】include 引用
│                                   ← 【修改2】do_syscall_64() 加计数
│
└── kernel/sys.c                    ← 【修改3】include 引用
                                    ← 【修改4】计数器定义 + 新系统调用实现 + 导出符号
```

---

## 二、为什么需要新建 syscall_stats.h？

### 2.1 两个文件需要共享同一个数组

计数数组 `syscall_counts[]` 在 `kernel/sys.c` 里定义，但 `arch/x86/entry/common.c` 需要访问它来计数。

如果没有头文件：
- `common.c` 不知道这个数组存在 → 编译时报 `undefined symbol`
- `sys.c` 定义了但别处找不到 → 链接时找不到符号

### 2.2 头文件的工作原理

```
syscall_stats.h 的内容：
  #ifndef _LINUX_SYSCALL_STATS_H
  #define _LINUX_SYSCALL_STATS_H
  ...
  #endif

kernel/sys.c 的效果：
  #include <linux/syscall_stats.h>   ← 把头文件内容复制进来
  atomic64_t syscall_counts[MAX];    ← 编译器知道这个类型是什么

arch/x86/entry/common.c 的效果：
  #include <linux/syscall_stats.h>   ← 把头文件内容复制进来
  atomic64_inc(&syscall_counts[nr]); ← 编译器知道这个变量存在
```

**头文件本质上是一个"公共声明文件"**：把类型、变量声明、宏定义等放在一个公共文件里，让多个 `.c` 文件都能"看到"并使用它们。

### 2.3 文件内容

```c
/* include/linux/syscall_stats.h */

#ifndef _LINUX_SYSCALL_STATS_H
#define _LINUX_SYSCALL_STATS_H

/*
 * MAX_SYSCALL_COUNT：系统调用号的最大范围
 *
 * 为什么是 1024？
 * 本项目新增的系统调用号是 548，数组必须覆盖这个索引。
 * 1024 同时覆盖 syscall_64.tbl 允许的本地编号区间 0~1023。
 */
#define MAX_SYSCALL_COUNT 1024

/*
 * syscall_counts：系统调用计数器数组
 *
 * atomic64_t 是 Linux 内核提供的 64 位原子整数类型。
 * 使用 atomic64_inc(&syscall_counts[nr]) 可以原子地+1，
 * 保证多核 CPU 并行时计数不会出错。
 *
 * extern 关键字声明这是一个"外部"变量——定义在其他文件里。
 * 这里只是声明，不是定义（不分配空间）。
 */
extern atomic64_t syscall_counts[MAX_SYSCALL_COUNT];

#endif /* _LINUX_SYSCALL_STATS_H */
```

---

## 三、修改 syscall_64.tbl（注册新系统调用）

### 3.1 这个文件是做什么的？

`arch/x86/entry/syscalls/syscall_64.tbl` 是 Linux 内核的**系统调用注册表**。每一行描述一个系统调用号和它对应的处理函数。

内核引导时，会读取这个文件，生成 `sys_call_table[]` 函数指针数组。

### 3.2 文件格式

每一行有 **4 列**，用 Tab 分隔：

```
编号     架构    调用名                     处理函数
```

- **编号**：系统调用号（0~1023），用户程序调用时用这个号
- **架构**：`common` 表示所有架构都支持，`64` 表示仅 64 位
- **调用名**：用户程序看到的名字（如 `getpid`）
- **处理函数**：内核里实际的处理函数名（如 `sys_getpid`）

### 3.3 追加的内容

在 `syscall_64.tbl` **末尾**（注意是末尾，不是中间随便某个地方）追加一行：

```
548     common  get_syscall_stats      sys_get_syscall_stats
```

### 3.4 为什么格式是 Tab 而不是空格？

内核源码表格通常使用 Tab 对齐；按原文件风格使用 Tab 可以避免人工检查时出现列错位。

### 3.5 为什么选 548？

Linux 6.12.22 的调用表说明 512~547 是历史 x32 专用区间，548 及以上可用于非 x32 调用，因此本项目选择 548。切换内核版本时必须重新检查该版本的 `syscall_64.tbl`。

---

## 四、修改 common.c（拦截计数）

### 4.1 这个文件是做什么的？

`arch/x86/entry/common.c` 包含 `do_syscall_64()` 函数——x86_64 架构所有系统调用的总入口。**任何 64 位系统调用都会先经过这里**。

### 4.2 修改点一：添加头文件引用

在文件开头的 `#include` 区域添加：

```c
#include <linux/syscall_stats.h>
```

这一行让编译器知道 `MAX_SYSCALL_COUNT` 宏和 `syscall_counts` 数组的存在。

### 4.3 修改点二：在 do_syscall_64() 中插入计数

找到 `do_syscall_64()` 函数，在它的函数体里找到：

```c
instrumentation_begin();
```

在这行**之后**、`do_syscall_x64()` 分发之前插入：

```c
/* 计数系统调用（nr 是从 rax 寄存器取出的调用号）*/
if (nr >= 0 && nr < MAX_SYSCALL_COUNT)
    atomic64_inc(&syscall_counts[nr]);
```

### 4.4 为什么必须在这两个位置之间？

```
do_syscall_64() 的关键顺序：

  1. nr = syscall_enter_from_user_mode(regs, nr)
  2. instrumentation_begin()
  3. [这里计数]                         ← ✅ 普通 atomic64 API 可用
  4. do_syscall_x64()/do_syscall_x32()  ← 分发
  5. instrumentation_end()

  ⚠️ do_syscall_64() 标记为 noinstr，普通 atomic64 API 不应放到
     instrumentation_begin() 之前。
```

### 4.5 为什么用 atomic64_inc()？

`atomic64_inc()` 提供 64 位原子递增，既避免多核丢计数，也比 32 位计数器更晚回绕。

在多核 CPU 上，如果两个 CPU 同时执行这段代码：

```
没有 LOCK INC：
  CPU A: 读 counts[nr] = 100
  CPU B: 读 counts[nr] = 100   ← 两个 CPU 读到同一个旧值
  CPU A: 加 1，写回 = 101
  CPU B: 加 1，写回 = 101       ← 覆盖了 A 的结果，应该变成 102
  结果错误 ❌

有 LOCK INC：
  CPU A: LOCK INC [counts[nr]]  ← LOCK 前缀锁住总线
  CPU A: counts[nr] = 101
  CPU B: 等待（A 完成）
  CPU B: LOCK INC [counts[nr]]
  CPU B: counts[nr] = 102
  结果正确 ✓
```

### 4.6 为什么用 likely() 包装？

`likely()` 和 `unlikely()` 是 Linux 内核的分支预测提示宏：

```c
if (likely(unr < NR_syscalls))
    // 告诉 CPU："这个分支大概率会成立"
```

实际上 `likely()` 就是 `__builtin_expect(..., 1)`，让编译器生成更优化的机器码。在系统调用场景下，调用号合法是大概率事件，所以用 `likely()` 提示 CPU 优化分支预测。

---

## 五、修改 sys.c（计数实现 + 新系统调用）

### 5.1 这个文件是做什么的？

`kernel/sys.c` 是 Linux 内核最通用的系统调用实现文件，包含了许多基础系统调用的实现（`getpid`、`nice`、`exit`、`reboot` 等）。

我们在这里：
1. 添加 `syscall_stats.h` 引用
2. 定义计数器数组 `syscall_counts[]`
3. 实现 `get_syscall_stats` 系统调用的处理函数
4. 导出符号让内核模块可以访问

### 5.2 修改点一：添加头文件引用

在 `kernel/sys.c` 开头的 `#include` 区域添加：

```c
#include <linux/syscall_stats.h>
#include <linux/slab.h>
```

### 5.3 修改点二：文件末尾添加计数器和实现

在文件**最后一行代码之后**添加：

```c
atomic64_t syscall_counts[MAX_SYSCALL_COUNT];

SYSCALL_DEFINE2(get_syscall_stats, u64 __user *, counts, int, max_nr)
{
    int i, nr;
    u64 *snapshot;

    if (!counts)
        return -EFAULT;
    if (max_nr <= 0)
        return -EINVAL;

    nr = (max_nr < MAX_SYSCALL_COUNT) ? max_nr : MAX_SYSCALL_COUNT;

    snapshot = kmalloc_array(nr, sizeof(*snapshot), GFP_KERNEL);
    if (!snapshot)
        return -ENOMEM;

    for (i = 0; i < nr; i++)
        snapshot[i] = (u64)atomic64_read(&syscall_counts[i]);

    if (copy_to_user(counts, snapshot, nr * sizeof(*snapshot))) {
        kfree(snapshot);
        return -EFAULT;
    }

    kfree(snapshot);
    return nr;
}

/*
 * EXPORT_SYMBOL — 导出符号给内核模块使用
 *
 * 默认情况下，内核符号只能被内核源码树中的代码访问。
 * 加了 EXPORT_SYMBOL 之后，加载到内核的模块（.ko 文件）
 * 就可以通过 extern 声明来访问这个变量。
 *
 * 为什么需要导出？
 *   fys_module 是一个独立编译的内核模块，不在内核源码树里。
 *   它需要读取 syscall_counts[]，但模块和内核本体是分开编译的，
 *   链接时模块不知道 syscall_counts 的地址在哪里。
 *   EXPORT_SYMBOL 把这个变量的地址注册到内核符号表，
 *   模块加载时，内核模块加载器（depmod）会更新模块依赖数据库，
 *   insmod 就能找到这个符号了。
 *
 * _GPL 后缀：只有声明了 MODULE_LICENSE("GPL") 的模块才能访问。
 *            如果模块用 MIT 或 BSD 许可证，加载时会报错：
 *            "Unknown symbol syscall_counts (err -2)"
 */
EXPORT_SYMBOL_GPL(syscall_counts);
```

### 5.4 为什么要用 copy_to_user 而不是直接赋值？

用户程序提供的 `counts` 指针来自用户空间。**用户可能故意或无意地传入一个非法地址**。

直接赋值：
```c
counts[i] = val;  // ❌ 如果 counts 指向非法地址，内核崩溃
```

用 `copy_to_user()`：
```c
copy_to_user(counts, snapshot, bytes);  // ✓ 检查地址，不合法返回 -EFAULT
```

内核代码不能直接解引用用户指针；本项目先形成内核快照，再一次性复制，避免逐项复制失败后留下半更新结果。

---

## 六、完整修改流程图

```
修改前的 do_syscall_64()：
───────────────────────────────────────────────────
  nr = regs->ax;
  if (likely(unr < NR_syscalls)) {
      ops = *sys_call_table(regs, unr);
      ...
  }
───────────────────────────────────────────────────

修改后的 do_syscall_64()：
───────────────────────────────────────────────────
  nr = syscall_enter_from_user_mode(regs, nr);
  instrumentation_begin();
  if (nr >= 0 && nr < MAX_SYSCALL_COUNT)        ← 【新增】
      atomic64_inc(&syscall_counts[nr]);         ← 【新增】
  do_syscall_x64(regs, nr);                      ← 分发
  instrumentation_end();
───────────────────────────────────────────────────
```

---

## 七、验证修改是否正确

### 7.1 检查头文件语法

```bash
cd ~/src/linux-6.12.22/
grep -n "syscall_stats.h" include/linux/syscall_stats.h
# 应该看到头文件内容

grep -n "MAX_SYSCALL_COUNT" include/linux/syscall_stats.h
# 应该看到 1024
```

### 7.2 检查 common.c 引用

```bash
grep -n "syscall_stats.h" arch/x86/entry/common.c
# 应该看到新增的 #include 行

grep -n "atomic64_inc.*syscall_counts" arch/x86/entry/common.c
# 应该看到新增的计数代码
```

### 7.3 检查 sys.c 实现

```bash
grep -n "syscall_counts" kernel/sys.c
# 应该看到：数组定义 + get_syscall_stats 实现 + EXPORT_SYMBOL_GPL

grep -n "get_syscall_stats" kernel/sys.c
# 应该看到 SYSCALL_DEFINE2 和 sys_get_syscall_stats
```

---

## 八、继续阅读

- [内核编译与安装流程 →](04-build-and-install.md)
- [内核模块开发详解 →](05-kernel-module.md)
