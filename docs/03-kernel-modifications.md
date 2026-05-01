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
  atomic_t syscall_counts[MAX];      ← 编译器知道这个类型是什么

arch/x86/entry/common.c 的效果：
  #include <linux/syscall_stats.h>   ← 把头文件内容复制进来
  atomic_inc(&syscall_counts[nr]);  ← 编译器知道这个变量存在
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
 * 为什么是 512？
 * Linux 定义 NR_syscalls = 512，意味着系统调用号 0~511 是合法范围。
 * 超过 511 的调用号，内核会直接返回 -ENOSYS（未实现）。
 * 我们定义 512 个计数器，正好覆盖所有可能的调用号。
 */
#define MAX_SYSCALL_COUNT 512

/*
 * syscall_counts：系统调用计数器数组
 *
 * atomic_t 是 Linux 内核提供的原子整数类型。
 * 使用 atomic_inc(&syscall_counts[nr]) 可以原子地+1，
 * 保证多核 CPU 并行时计数不会出错。
 *
 * extern 关键字声明这是一个"外部"变量——定义在其他文件里。
 * 这里只是声明，不是定义（不分配空间）。
 */
extern atomic_t syscall_counts[MAX_SYSCALL_COUNT];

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

这个文件被内核构建系统解析时，用 **Tab 字符** 作为分隔符。如果用了空格，内核引导时会解析错误，导致所有系统调用注册混乱。复制时要确保是 Tab。

### 3.5 为什么选 548？

Linux 的系统调用号分布在 0~1023 之间，其中 0~511 是标准系统调用，512~1023 是本地系统调用。

查看现有的 `syscall_64.tbl`，看看 548 附近是否有空位——选一个完全空闲的编号即可。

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

找到 `do_syscall_64()` 函数，在它的函数体里，找到这行：

```c
if (likely(unr < NR_syscalls)) {
```

在这行**之前**插入：

```c
/* 计数系统调用（nr 是从 rax 寄存器取出的调用号）*/
if (nr >= 0 && nr < MAX_SYSCALL_COUNT)
    atomic_inc(&syscall_counts[nr]);
```

### 4.4 为什么必须在这两个位置之间？

```
do_syscall_64() 的执行顺序：

  1. nr = regs->ax;          ← 从寄存器取出调用号（此时 nr 是原始的）
  2. [这里可以插计数]          ← ✅ 我们把计数放这里
  3. if (likely(unr < NR_syscalls))  ← 检查调用号是否合法
  4. ops = *sys_call_table[unr]();    ← 分发到具体处理函数
  5. regs->ax = ops;          ← 把返回值写回 rax

  ⚠️ 如果放在第 4 步之后：那些调用号不存在的系统调用就计不到了
  ⚠️ 如果放在第 1 步之前：nr 还没取出来，值不对
```

### 4.5 为什么用 atomic_inc()？

`atomic_inc()` 是"原子递增"操作。翻译成 CPU 指令就是 `LOCK INC`。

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
```

### 5.3 修改点二：文件末尾添加计数器和实现

在文件**最后一行代码之后**添加：

```c
/*
 * syscall_counts — 系统调用计数器数组
 *
 * ATOMIC_INIT(0)：初始化为全 0。
 * 这个数组分配在 BSS 段，内核启动时自动清零，不需要手动初始化。
 */
atomic_t syscall_counts[MAX_SYSCALL_COUNT] = ATOMIC_INIT(0);

/*
 * SYSCALL_DEFINE2 — 定义一个两个参数的系统调用
 *
 * 展开后相当于：
 *   asmlinkage long sys_get_syscall_stats(int __user *counts, int max_nr)
 *
 * 逐个参数解释：
 *   asmlinkage：告诉 GCC 从栈（而非寄存器）取参数。
 *                这是 Linux 系统调用的标准调用约定，所有 sys_* 函数都要加。
 *   long：返回值类型，负数表示错误码，正数表示成功。
 *   int __user * counts：用户空间的指针。
 *                __user 是内核注释习惯，提醒开发者这是用户空间数据，
 *                访问时必须用 put_user / copy_to_user 等安全函数。
 *   int max_nr：第二个参数，用户传入的数组长度。
 */
SYSCALL_DEFINE2(get_syscall_stats, int __user *, counts, int, max_nr)
{
    int i, nr;

    /*
     * 边界处理：用户可能传入非常大的 max_nr，
     * 我们只处理 [0, MAX_SYSCALL_COUNT) 范围。
     */
    nr = (max_nr < MAX_SYSCALL_COUNT) ? max_nr : MAX_SYSCALL_COUNT;

    /*
     * 遍历所有计数器，把值从内核空间拷贝到用户空间。
     *
     * atomic_read() 原子读取，比普通数组访问多一条 LOCK MOV 指令。
     * 在多核环境下，这是必须的——虽然不同元素的读取可以并行，
     * 但我们用原子变量保持一致性。
     *
     * put_user(val, &counts[i])：
     *   检查 counts[i] 是否是合法的用户空间地址
     *   如果是，把 val 写进去
     *   如果不是（内核 bug 或恶意程序），返回 -EFAULT
     *   这防止了把数据写到错误地址（安全关键！）
     */
    for (i = 0; i < nr; i++) {
        int val = atomic_read(&syscall_counts[i]);
        if (put_user(val, &counts[i]))
            return -EFAULT;
    }

    return nr;  /* 返回实际写入的计数个数 */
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
EXPORT_SYMBOL(syscall_counts);
```

### 5.4 为什么要用 put_user 而不是直接赋值？

用户程序提供的 `counts` 指针来自用户空间。**用户可能故意或无意地传入一个非法地址**。

直接赋值：
```c
counts[i] = val;  // ❌ 如果 counts 指向非法地址，内核崩溃
```

用 put_user：
```c
put_user(val, &counts[i]);  // ✓ 先检查地址合法性，不合法返回 -EFAULT
```

内核代码中，**所有访问用户空间指针的地方都必须用 put_user / copy_to_user**，这是内核编程的安全规范。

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
  nr = regs->ax;
  if (nr >= 0 && nr < MAX_SYSCALL_COUNT)       ← 【新增】
      atomic_inc(&syscall_counts[nr]);          ← 【新增】
  if (likely(unr < NR_syscalls)) {
      ops = *sys_call_table(regs, unr);
      ...
  }
───────────────────────────────────────────────────
```

---

## 七、验证修改是否正确

### 7.1 检查头文件语法

```bash
cd /usr/src/linux-6.12.22/
grep -n "syscall_stats.h" include/linux/syscall_stats.h
# 应该看到头文件内容

grep -n "MAX_SYSCALL_COUNT" include/linux/syscall_stats.h
# 应该看到 512
```

### 7.2 检查 common.c 引用

```bash
grep -n "syscall_stats.h" arch/x86/entry/common.c
# 应该看到新增的 #include 行

grep -n "atomic_inc.*syscall_counts" arch/x86/entry/common.c
# 应该看到新增的计数代码
```

### 7.3 检查 sys.c 实现

```bash
grep -n "syscall_counts" kernel/sys.c
# 应该看到：数组定义 + get_syscall_stats 实现 + EXPORT_SYMBOL

grep -n "get_syscall_stats" kernel/sys.c
# 应该看到 SYSCALL_DEFINE2 和 sys_get_syscall_stats
```

---

## 八、继续阅读

- [内核编译与安装流程 →](04-build-and-install.md)
- [内核模块开发详解 →](05-kernel-module.md)
