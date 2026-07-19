# Makefile — 内核模块编译配置
# ================================
#
# 【作用】
#   这是一个标准的内核模块 Makefile，用于把 fys_module.c 编译成
#   可加载的内核模块文件 fys_module.ko。
#
# 【使用方法】
#   make              # 编译模块
#   make clean        # 清除编译产物
#   sudo insmod fys_module.ko   # 加载模块
#   sudo rmmod fys_module       # 卸载模块
#
# 【工作原理】
#   正常的用户程序 make 是在当前目录找源码，链接成可执行文件。
#   内核模块的编译则不同——它需要内核头文件和内核构建系统。
#   
#   obj-m 表示这是一个要构建成模块（.ko）的目标。
#   make -C 会切换到内核源码目录，利用那里的 Makefile 进行构建。
#   M= 指定内核模块源码在本目录（而非内核源码目录）。
#
#   make 会在 /lib/modules/$(uname -r)/build 找到内核构建系统，
#   然后编译 M= 指定的目录里的 .c 文件。
#

# KERNELRELEASE 由内核构建系统自动导出，表示当前运行内核的版本。
# /lib/modules/$(KERNELRELEASE)/build 通常是一个指向内核源码的符号链接。
KERNELRELEASE := $(shell uname -r)
KDIR ?= /lib/modules/$(KERNELRELEASE)/build

# 模块名称（编译产物为 fys_module.ko）
obj-m := fys_module.o

# 默认目标：调用内核构建系统
all:
	@echo "Building fys_module.ko for kernel $(KERNELRELEASE)..."
	@echo "Build command: make -C $(KDIR) M=$(CURDIR) modules"
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

# 清除编译产物
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

# 加载模块（需要 sudo）
load:
	sudo insmod fys_module.ko
	@echo "Module loaded. Run 'cat /proc/syscall_activity' to see output."

# 卸载模块（需要 sudo）
unload:
	sudo rmmod fys_module

# 查看内核日志（查看模块加载信息）
dmesg-tail:
	sudo dmesg | tail -10

.PHONY: all clean load unload dmesg-tail
