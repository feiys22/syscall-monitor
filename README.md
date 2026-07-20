# Linux 系统调用监控项目

[![CI](https://github.com/feiys22/syscall-monitor/actions/workflows/ci.yml/badge.svg)](https://github.com/feiys22/syscall-monitor/actions/workflows/ci.yml)

一个面向教学实验的 Linux x86_64 系统调用监控项目：修改 Linux 6.12.22
内核，在系统调用入口维护 64 位计数器，通过自定义系统调用导出快照，
再由内核模块通过 `/proc/syscall_activity` 展示调用速率 Top 10。

> 本项目需要编译并启动自定义内核，不是可直接用于生产环境的监控工具。

## 目录导航

| 文件 | 内容 |
|------|------|
| **README.md**（本文件） | 项目总览、快速开始 |
| **docs/01-background.md** | 背景知识：系统调用、内核模块、用户空间程序 |
| **docs/02-requirements.md** | 项目需求与设计目标 |
| **docs/03-kernel-modifications.md** | 内核修改详解：拦截系统调用 + 添加新系统调用 |
| **docs/04-build-and-install.md** | 内核编译、安装、验证完整流程 |
| **docs/05-kernel-module.md** | 内核模块开发：proc 接口、定时器、Top-N 排序 |
| **docs/06-userspace-program.md** | 用户空间测试程序 |
| **docs/07-faq.md** | 常见问题与调试方法 |
| **.github/workflows/ci.yml** | GitHub Actions：对 Linux v6.12.22 运行 `git apply --check` 并编译用户态程序 |

---

## 项目成果一览

> **补丁来源说明**：`kernel_modifications/linux-6.12.22-syscall-stats.patch` 是本项目唯一可直接应用的完整补丁，已通过 `.github/workflows/ci.yml` 对 Linux v6.12.22 的 `git apply --check` 校验；它也是文档与教学片段的事实来源。
>
> `syscall_stats.h`、`common.c.patch`、`sys.c.patch`、`syscall_64.tbl.patch` 是为了方便分步讲解而保留下来的教学片段，其代码指令、插入锚点和顺序均与完整补丁保持一致，但**不要手工逐个应用**——请优先使用上面的 `git apply`。

```
syscall-monitor/
├── docs/                        ← 详细文档（学习理解用）
│   ├── 01-background.md
│   ├── 02-requirements.md
│   ├── 03-kernel-modifications.md
│   ├── 04-build-and-install.md
│   ├── 05-kernel-module.md
│   ├── 06-userspace-program.md
│   └── 07-faq.md
│
├── kernel_modifications/         ← 内核源码修改（放入内核源码树后重新编译）
│   ├── linux-6.12.22-syscall-stats.patch ← 可直接应用的完整补丁
│   ├── syscall_stats.h          ← 新建头文件
│   ├── common.c.patch           ← 教学用修改片段
│   ├── sys.c.patch              ← 教学用修改片段
│   └── syscall_64.tbl.patch     ← 教学用修改片段
│
├── userspace_program/           ← 用户空间程序
│   └── test_stats.c
│
├── kernel_module/               ← 内核模块
│   ├── fys_module.c
│   └── Makefile
│
└── .github/workflows/           ← CI
    └── ci.yml
```

---

## 快速开始

### 环境要求

- Linux x86_64（推荐 Ubuntu 22.04+）
- 内核版本 6.12.22（与本项目自定义内核版本一致）
- GCC 编译器
- `sudo` 权限
- 至少 30GB 磁盘空间（编译内核需要）

### 第一步：理解项目（docs/）

按顺序阅读 `docs/` 下的文档：

```
docs/01-background.md    ← 先读这个，搞清楚基本概念
docs/02-requirements.md  ← 知道要做什么
docs/03-kernel-modifications.md  ← 理解内核改了什么
docs/04-build-and-install.md   ← 跟着做编译和安装
docs/05-kernel-module.md        ← 做内核模块
docs/06-userspace-program.md    ← 做用户程序
docs/07-faq.md                  ← 遇到问题查这里
```

### 第二步：编译自定义内核

```bash
# 1. 在普通用户目录获取内核源码
mkdir -p ~/src && cd ~/src
wget https://mirrors.edge.kernel.org/pub/linux/kernel/v6.x/linux-6.12.22.tar.xz
tar xf linux-6.12.22.tar.xz
cd linux-6.12.22/

# 2. 先检查、再应用完整补丁
git apply --check /path/to/syscall-monitor/kernel_modifications/linux-6.12.22-syscall-stats.patch
git apply /path/to/syscall-monitor/kernel_modifications/linux-6.12.22-syscall-stats.patch

# 3. 编译内核；编译阶段不要使用 sudo
# 虚拟机内请根据内存调整并行度，例如 8 GB 内存可先从 -j4 开始
make olddefconfig
make -j4

# 4. 安装新内核
sudo make modules_install
sudo make install
sudo update-grub
sudo reboot
```

### 第三步：编译用户程序

```bash
gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -Werror \
    -o test_stats userspace_program/test_stats.c
./test_stats
```

### 第四步：编译并加载内核模块

```bash
cd kernel_module/
make
sudo insmod fys_module.ko
cat /proc/syscall_activity
sudo rmmod fys_module
```

---

## 项目原理一句话总结

> 在 Linux 内核的 `do_syscall_64()` 里对每个触发的系统调用做原子计数，通过一个新的 `get_syscall_stats` 系统调用把计数数组暴露给用户空间，再用一个内核模块实时采样计算速率，通过 `/proc` 接口输出 Top 10 排行榜。

---

## 学习路线图

```
第一阶段：概念（docs/01 + 02）
  └─> 什么是系统调用？什么是内核模块？我们要做什么？

第二阶段：内核修改（docs/03 + 04）
  └─> 在哪里改？改什么？为什么这样改？
  └─> 亲手编译一遍内核（最耗时的步骤）

第三阶段：内核模块（docs/05）
  └─> 如何写一个内核模块？
  └─> proc 接口、定时器、原子操作

第四阶段：用户程序（docs/06）
  └─> 如何调用自定义系统调用？

第五阶段：调试（docs/07）
  └─> 遇到问题怎么排查？
```

---

## 版本说明

- **目标内核版本**：Linux 6.12.22 x86_64
- **自定义系统调用号**：548
- **系统调用名称**：`get_syscall_stats`
- **计数器范围**：0~1023，使用 `atomic64_t`
- **内核模块名称**：`fys_module`
- **内核模块 /proc 入口**：`/proc/syscall_activity`

---

## v1.1 修正

- 将计数范围从 512 扩展到 1024，消除访问 `nm[548]` 的越界问题；
- 将内核计数器升级为 `atomic64_t`，降低高频调用下的回绕风险；
- `/proc` 读取改用 `simple_read_from_buffer()`，正确处理读取长度与偏移；
- 在读取速率数组时使用快照与自旋锁，避免定时器和读取路径并发访问；
- 移除硬编码内核版本，运行时读取当前内核 release；
- 补充系统调用参数校验，并使用户程序与 64 位 ABI 保持一致。

项目经历了手动实现、跨版本排错和 Agent 辅助复现三轮实验。AI 工具用于检索、生成候选修改和复现流程；最终的接口定义、插入位置、边界处理与验证仍需结合官方内核源码逐项检查。详见 `docs/` 中的设计和问题记录。

## 许可证

MIT License — 详见 `LICENSE` 文件。
