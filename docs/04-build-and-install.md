# 内核编译与安装流程

> 亲手编译一遍 Linux 内核是很有意义的体验。整个过程可能需要 60~90 分钟（取决于 CPU 性能）。

---

## 一、准备工作

### 1.1 确认内核版本

内核源码的版本必须和目标运行内核版本一致。本项目基于 **Linux 6.12.22**。

```bash
# 查看当前运行的内核版本
uname -r
# 输出类似：6.12.22fys 或 6.12.22-generic

# 如果不一致，需要下载对应版本的源码
```

### 1.2 安装编译依赖

```bash
sudo apt update
sudo apt install -y \
    build-essential \
    libncurses-dev \
    libssl-dev \
    libelf-dev \
    bc \
    flex \
    bison \
    dwarves \
    pahole \
    zstd
```

**各依赖的作用**：

| 依赖 | 作用 |
|------|------|
| `build-essential` | GCC 编译器、make 等基础编译工具 |
| `libncurses-dev` | 提供 `make menuconfig` 图形化配置界面的库 |
| `libssl-dev` | 内核 TLS/SSL 相关模块需要 |
| `libelf-dev` | ELF 文件操作库，BPF/eBPF 需要 |
| `bc` | 内核配置脚本的计算器 |
| `flex` / `bison` | 词法/语法分析器，内核某些模块需要 |
| `dwarves` / `pahole` | DWARF 调试信息工具 |
| `zstd` | 内核镜像压缩工具 |

### 1.3 下载内核源码

```bash
mkdir -p ~/src
cd ~/src
wget https://mirrors.edge.kernel.org/pub/linux/kernel/v6.x/linux-6.12.22.tar.xz
tar xf linux-6.12.22.tar.xz
cd linux-6.12.22/
```

如果没有 `wget`，可以用 `curl`：

```bash
curl -O https://mirrors.edge.kernel.org/pub/linux/kernel/v6.x/linux-6.12.22.tar.xz
```

### 1.4 清理（如果是第二次编译）

如果是第二次编译同一个内核版本，先清理上一次构建的产物：

```bash
make clean       # 清除目标文件（保留 .config）
make mrproper    # 完全清除（包括 .config）
```

---

## 二、应用内核修改

> **请在以下两条路径中二选一**：推荐路径（`git apply` 一键应用）和讲解路径（手工分步）互斥；不要同时执行。

### 2.1 推荐路径：一键应用完整补丁

本仓库的 `linux-6.12.22-syscall-stats.patch` 已经过 CI 对 Linux v6.12.22 的 `git apply --check` 校验，可直接使用：

```bash
cd ~/src/linux-6.12.22
git apply --check /path/to/syscall-monitor/kernel_modifications/linux-6.12.22-syscall-stats.patch
git apply       /path/to/syscall-monitor/kernel_modifications/linux-6.12.22-syscall-stats.patch
```

只有 `--check` 成功后才正式应用。完整补丁会自动创建 `include/linux/syscall_stats.h`、修改 `arch/x86/entry/common.c` 与 `arch/x86/entry/syscalls/syscall_64.tbl`、并在 `kernel/sys.c` 的 `#endif /* CONFIG_COMPAT */` 之后追加计数器、导出和新系统调用。

应用完成后可以直接跳到 [第三节：配置内核](#三配置内核)。

### 2.2 讲解路径：手工分步（仅用于理解补丁内容）

> **以下 2.2.1–2.2.4 仅在你不想使用 `git apply`、而是手工分步重做修改时阅读；与 2.1 互斥。** 2.1 已应用完整补丁后不要重复执行下面任何命令。

#### 2.2.1 复制头文件

```bash
cp /path/to/syscall-monitor/kernel_modifications/syscall_stats.h \
   ~/src/linux-6.12.22/include/linux/
```

**原理**：`include/linux/` 是内核头文件的搜索路径。放进去之后，`#include <linux/syscall_stats.h>` 就能找到它。

#### 2.2.2 修改 syscall_64.tbl

```bash
# 先查看原文件的末尾，确认格式
tail -50 ~/src/linux-6.12.22/arch/x86/entry/syscalls/syscall_64.tbl
```

在文件**末尾**追加一行（注意用 Tab，不是空格）：

```
548	common	get_syscall_stats	sys_get_syscall_stats
```

可以用 `echo` 追加：

```bash
printf '548\tcommon\tget_syscall_stats\tsys_get_syscall_stats\n' >> \
    ~/src/linux-6.12.22/arch/x86/entry/syscalls/syscall_64.tbl
```

#### 2.2.3 修改 common.c

用 `grep` 找到需要修改的位置：

```bash
grep -n "instrumentation_begin" ~/src/linux-6.12.22/arch/x86/entry/common.c
grep -n "do_syscall_64"         ~/src/linux-6.12.22/arch/x86/entry/common.c
```

确认 `do_syscall_64()` 中存在 `instrumentation_begin()`。

在 `<linux/init.h>` 之后追加 `#include`：

```bash
# 在 arch/x86/entry/common.c 顶部 include 区域、<linux/init.h> 之后添加
# 具体行号需要根据文件内容确定
```

修改 `do_syscall_64()` 函数体，在 `instrumentation_begin()` 之后、`do_syscall_x64()`/`do_syscall_x32()` 分发之前插入计数代码：

```c
if (nr >= 0 && nr < MAX_SYSCALL_COUNT)
    atomic64_inc(&syscall_counts[nr]);
```

#### 2.2.4 修改 sys.c

在 `<linux/uaccess.h>` 之后、`<asm/io.h>` 之前按以下顺序追加两个 `#include`：

```c
#include <linux/slab.h>
#include <linux/syscall_stats.h>
```

然后在 `kernel/sys.c` **最后一个 `#endif /* CONFIG_COMPAT */` 之后**追加（顺序必须为「定义 → 导出 → 实现」三块）：

```c
atomic64_t syscall_counts[MAX_SYSCALL_COUNT];
EXPORT_SYMBOL_GPL(syscall_counts);

SYSCALL_DEFINE2(get_syscall_stats, u64 __user *, counts, int, max_nr)
{
    u64 *snapshot;
    int i, nr;
    /* ... 见 docs/03 §5.3 完整实现 ... */
}
```

> **⚠️ 重要**：建议用 `nano` 或 `vim` 手动编辑，不要用 `>>` 之类的脚本追加；位置必须落在 `#endif /* CONFIG_COMPAT */` **之后**、不是之前。

```bash
nano ~/src/linux-6.12.22/kernel/sys.c
```

---

## 三、配置内核

### 3.1 什么是 .config？

编译内核前，需要先告诉内核构建系统"要编译哪些模块"。这个配置信息存在 `.config` 文件里。

### 3.2 快速方法：复制现有配置

从当前运行内核的配置开始，做最小化修改：

```bash
cp /boot/config-$(uname -r) .config
```

然后让构建系统根据新的内核版本更新配置（自动处理新增/删除的选项）：

```bash
make olddefconfig
```

### 3.3 手动微调（可选）

如果想手动调整某些选项：

```bash
make menuconfig
```

这会打开一个 NCurses 图形界面，可以浏览和修改内核配置项。一般不需要改，保持默认就好。

---

## 四、编译内核

### 4.1 开始编译

```bash
make -j4
```

虚拟机中不要默认用满全部核心。先根据内存保守选择并行度，例如 8 GB 内存从 `-j4` 开始；若发生 OOM，再降低并行度。

**编译时间**：第一次编译约 30~60 分钟，取决于 CPU 性能。后续增量编译会快很多。

### 4.2 编译过程中的输出

编译过程中你会看到类似这样的输出：

```
  CC      arch/x86/entry/common.o        ← 正在编译 common.c
  CC      kernel/sys.o                   ← 正在编译 sys.c
  LD      vmlinux                       ← 链接生成 vmlinux（内核镜像）
  BTF     vmlinux.o                     ← 生成 BTF 调试信息
  GZIP    arch/x86/boot/bzImage         ← 压缩内核镜像
```

### 4.3 编译出错怎么办

常见错误：

| 错误信息 | 原因 | 解决 |
|---------|------|------|
| `fatal error: linux/syscall_stats.h: No such file` | 头文件没放对位置 | 重新复制到 `include/linux/` |
| `implicit declaration of function atomic64_inc` | 头文件没有 include | 检查 `#include` 是否在 common.c 开头 |
| `unknown type name atomic64_t` | 同上 | 同上 |
| `make: *** No rule to make target` | 不在正确的目录 | `cd ~/src/linux-6.12.22/` |

**如何排查**：
1. 看报错信息，找第一行 "error:" 开头的行
2. 记下文件名和行号
3. 去对应文件检查该位置是否正确修改

---

## 五、安装内核

### 5.1 安装模块

```bash
sudo make modules_install
```

这会把编译好的内核模块（`.ko` 文件）安装到 `/lib/modules/$(uname -r)/` 目录下；目录名以构建时 `LOCALVERSION` 为准，可能包含你设置的 `LOCALVERSION` 后缀（例如 `6.12.22-fys`）。

### 5.2 安装内核镜像

```bash
sudo make install
```

这会把压缩后的内核镜像 `bzImage` 复制到 `/boot/` 目录，并更新 GRUB 引导加载器。

### 5.3 更新 GRUB（如果 make install 没有自动更新）

```bash
sudo update-grub
```

### 5.4 确认内核已安装

```bash
ls /boot/vmlinuz-*        # 应该看到新内核镜像
ls /lib/modules/          # 应该看到新内核的模块目录
```

---

## 六、重启并验证

### 6.1 重启

```bash
sudo reboot
```

在 GRUB 启动界面，选择新内核（通常在第一位，或进入"高级选项"子菜单）。

### 6.2 验证内核版本

重启后，打开终端：

```bash
uname -r
# 应输出形如 6.12.22-<localversion> 的字符串，包含本项目目标基线
# 6.12.22 与你的 LOCALVERSION 后缀；以构建配置为准。
```

### 6.3 验证系统调用注册

```bash
# 查看新系统调用是否注册
cat /proc/kallsyms | grep get_syscall_stats
# 应该看到 sys_get_syscall_stats 的地址

# 或者
sudo cat /proc/kallsyms | grep "get_syscall_stats"
```

### 6.4 验证计数数组存在

```bash
sudo cat /proc/kallsyms | grep syscall_counts
# 应该看到 syscall_counts 的地址
```

---

## 七、常见问题

### Q1：编译中途崩溃（OOM）

内核编译非常耗内存。如果内存不足（尤其是在虚拟机里），可以：

1. 减少并行编译的核心数：`-j4` 而不是 `-j$(nproc)`
2. 关闭一些不需要的内核功能

### Q2：重启后新内核不在 GRUB 列表里

```bash
sudo update-grub
```

或者手动把内核镜像加到 GRUB。

### Q3：编译报错 "modules_install" 失败

通常是权限问题，或者磁盘空间不足。检查 `/lib/modules/` 所在磁盘是否有足够空间。

---

## 八、继续阅读

- [内核模块开发详解 →](05-kernel-module.md)
- [用户空间测试程序 →](06-userspace-program.md)
