# Linux 系统调用监控项目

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

---

## 项目成果一览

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
│   ├── syscall_stats.h          ← 新建头文件
│   ├── common.c.patch           ← 拦截计数
│   └── sys.c.patch             ← 计数器实现 + 新系统调用
│
├── userspace_program/           ← 用户空间程序
│   └── test_stats.c
│
└── kernel_module/               ← 内核模块
    ├── fys_module.c
    └── Makefile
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
# 1. 获取内核源码
cd /usr/src/
sudo wget https://mirrors.edge.kernel.org/pub/linux/kernel/v6.x/linux-6.12.22.tar.xz
sudo tar xf linux-6.12.22.tar.xz
cd linux-6.12.22/

# 2. 应用内核修改（详见 docs/04-build-and-install.md）
# 复制 kernel_modifications/ 下的文件到对应位置

# 3. 编译内核（约 20~40 分钟）
sudo make -j$(nproc)   # 使用所有 CPU 核心加速

# 4. 安装新内核
sudo make modules_install
sudo make install
sudo update-grub
sudo reboot
```

### 第三步：编译用户程序

```bash
gcc -o test_stats userspace_program/test_stats.c
sudo ./test_stats
```

### 第四步：编译并加载内核模块

```bash
cd kernel_module/
make
sudo insmod fys_module.ko
cat /proc/syscall_activity
sudo rmmod fys_module 
/*fys为作者笔名，可任意更改*/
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

- **内核版本**：6.12.22feiyesheng（自定义添加了 `EXPORT_SYMBOL`）
- **自定义系统调用号**：548
- **系统调用名称**：`get_syscall_stats`
- **内核模块名称**：`fys_module`
- **内核模块 /proc 入口**：`/proc/syscall_activity`

---

在实际项目过程中，我在最后又用虚拟机＋openclaw复现了这一过程，在这个教程的提示下，发现其效率惊人的迅速，整个过程我输入的提示词不超过100字，动手时间大约只有10分钟（基本是安装配置openclaw），也欢迎大家尝试使用agent复现。

## 许可证

MIT License — 详见 `LICENSE` 文件。
