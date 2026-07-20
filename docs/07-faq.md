# 常见问题与调试

> 遇到问题先来这里看看，说不定已经有答案了。

---

## 一、编译相关问题

### Q1：make 报错 "No such file or directory"

**错误示例**：
```
make: *** No rule to make target 'modules'.  Stop.
```

**原因**：不在内核源码目录里，或者 `make` 没有安装在内核构建系统的路径中。

**解决**：
```bash
cd ~/src/linux-6.12.22/    # 进入正确的目录
ls -la Makefile               # 确认 Makefile 存在
```

---

### Q2：编译报错 "fatal error: linux/syscall_stats.h: No such file"

**原因**：头文件没有复制到正确的位置。

**解决**：
```bash
ls ~/src/linux-6.12.22/include/linux/syscall_stats.h
# 如果不存在，说明没复制成功

sudo cp syscall-monitor/kernel_modifications/syscall_stats.h \
      ~/src/linux-6.12.22/include/linux/
```

---

### Q3：编译内核时内存不足（OOM）

**错误示例**：
```
Killed signal terminated program asan
g++: out of memory allocating [...]
```

**原因**：并行编译 `make -j$(nproc)` 使用了太多 CPU 核心，内存耗尽。

**解决**：
```bash
# 减少并行度，使用 4 核心
make -j4
```

---

### Q4：模块编译报错 "-Wframe-larger-than"

**错误示例**：
```
warning: the frame size of function 'rd' is larger than 16384 bytes
```

**原因**：函数里声明了过大的栈上数组（如 `char buf[65536]`）。

**解决**：改用 `kmalloc()` 在堆上分配内存。

---

## 二、内核启动问题

### Q5：重启后 GRUB 没有新内核

**原因**：`make install` 没有正确更新 GRUB 配置。

**解决**：
```bash
sudo update-grub
# 或者手动编辑 /boot/grub/grub.cfg
```

---

### Q6：内核启动时黑屏/卡住

**解决**：重启，在 GRUB 界面选择旧内核进入。然后：

```bash
# 查看是否有显卡驱动问题
dmesg | grep -i "nvidia\|amd\|i915"
```

如果是双显卡笔记本，可能需要在内核配置中禁用某些模块。

---

### Q7：编译的内核无法启动（panic）

**错误示例**：
```
Kernel panic - not syncing: VFS: Unable to mount root fs
```

**原因**：内核镜像安装不正确，或者 initrd/initramfs 没有正确生成。

**解决**：
```bash
# 确保 initramfs 正确生成
sudo update-initramfs -u
sudo update-grub
```

---

## 三、模块加载问题

### Q8：insmod 报错 "Unknown symbol syscall_counts"

**错误示例**：
```
insmod: ERROR: could not insert module fys_module.ko: Unknown symbol in module
```

**原因**：运行的内核不是添加了 `EXPORT_SYMBOL_GPL(syscall_counts)` 后重新编译的版本，或模块不是 GPL 模块。

**解决**：
1. 确认自定义内核已编译安装并重启
2. `uname -r` 确认显示的是应用了本补丁的 6.12.22 内核（具体后缀以 `LOCALVERSION` 为准，例如 `6.12.22-fys`）
3. `sudo cat /proc/kallsyms | grep syscall_counts` 确认符号存在

---

### Q9：insmod 报错 "Operation not permitted"

**错误示例**：
```
insmod: ERROR: could not insert module fys_module.ko: Operation not permitted
```

**原因**：没有用 `sudo` 运行，或者安全启动（Secure Boot）阻止了模块加载。

**解决**：
```bash
sudo insmod fys_module.ko
```

如果启用了 Secure Boot，需要禁用它，或者给模块签名。

---

### Q10：模块加载成功但 /proc/syscall_activity 无内容

**原因**：定时器需要约 3 秒才会触发第一次采样。

**解决**：等待 3 秒后再 `cat`。

也可以 `sudo dmesg | tail` 确认模块加载成功且没有错误。

---

## 四、运行时问题

### Q11：cat /proc/syscall_activity 显示全是 0

**原因**：
1. 定时器还没触发
2. 自定义内核没有正确安装（`syscall_counts` 是原始的未初始化状态）

**排查步骤**：
```bash
# 1. 确认内核版本
uname -r  # 应该是应用了本补丁的 6.12.22 内核（例如 6.12.22-fys）

# 2. 确认 syscall_counts 符号存在
sudo cat /proc/kallsyms | grep syscall_counts

# 3. 用 test_stats 直接调用 #548 系统调用，看计数是否有值
./test_stats
```

---

### Q12：程序运行时 `syscall(548)` 返回 -1

**排查**：
```bash
# 查看具体错误码
./test_stats
echo $?   # 打印退出码
perror("") # 看错误描述

# 常见原因：
# -EINVAL：参数不合法
# -ENOSYS：系统调用号不存在（内核还没正确安装）
# -EFAULT：用户空间指针非法
```

---

## 五、调试工具

### 5.1 dmesg 查看内核日志

```bash
sudo dmesg | tail -20        # 查看最近 20 条内核日志
sudo dmesg | grep fys_module # 只看模块相关的日志
sudo dmesg -w                # 实时跟踪（Ctrl+C 退出）
```

### 5.2 /proc/kallsyms 查看内核符号

```bash
sudo cat /proc/kallsyms | grep get_syscall_stats
sudo cat /proc/kallsyms | grep syscall_counts
```

### 5.3 /proc/modules 查看已加载模块

```bash
cat /proc/modules
# 输出格式：模块名 大小 使用计数 依赖 是否加载
```

### 5.4 lsmod 列出已加载模块

```bash
lsmod | grep fys_module
```

### 5.5 modinfo 查看模块信息

```bash
modinfo fys_module.ko
# 输出：作者、描述、许可证、参数、依赖等
```

---

## 六、调试技巧

### 6.1 在代码中加入 printk 调试

在内核模块的关键位置加入 `pr_info()` 或 `pr_err()`：

```c
pr_info("[fys_module] tcb called, cv[0]=%lu\n", cv[0]);
```

然后 `sudo dmesg | tail` 查看输出。

### 6.2 strace 跟踪系统调用

```bash
sudo strace -e trace=548 ./test_stats
```

`strace` 会打印出系统调用的参数和返回值。

### 6.3 内核配置开启调试选项

如果需要更深入的调试，可以在 `make menuconfig` 中开启：

```
Kernel hacking → Kernel debugging
Kernel hacking → Debug filesystem
Kernel hacking → Tracepoints
```

---

## 七、相关命令速查

| 命令 | 作用 |
|------|------|
| `make -j$(nproc)` | 编译内核（多核并行） |
| `sudo make modules_install` | 安装内核模块 |
| `sudo make install` | 安装内核镜像 |
| `sudo update-grub` | 更新 GRUB 引导菜单 |
| `sudo insmod xxx.ko` | 加载内核模块 |
| `sudo rmmod xxx` | 卸载内核模块 |
| `sudo dmesg \| tail` | 查看内核日志 |
| `cat /proc/kallsyms \| grep xxx` | 查找内核符号 |
| `lsmod` | 列出已加载模块 |
| `modinfo xxx.ko` | 查看模块信息 |

---

## 八、寻求帮助

如果遇到文档中没有的问题，可以尝试：

1. **搜索引擎**：用错误信息的关键片段搜索
2. **Stack Overflow**：搜索类似问题
3. **Linux 内核文档**：`~/src/linux-6.12.22/Documentation/`
4. **内核源码注释**：在内核源码目录里搜索相关函数
