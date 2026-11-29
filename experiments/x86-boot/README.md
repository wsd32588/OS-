# x86 BIOS 启动到 C

这个小实验放在 `experiments/x86-boot/`，有自己的 Makefile。选用传统 PC BIOS 和 32 位保护模式，可以看到固件交给启动代码后，汇编怎样把环境准备到足够运行 C 的程度。

## 在 WSL 运行

在 TinyOS 项目根目录输入下面两条命令。构建用本机 GCC 的 `-m32` 和 GNU Binutils。这里的 C 没有宿主头文件或运行库依赖，构建只需要编译器能生成 32 位对象。运行目标需要 `qemu-system-i386`，Ubuntu 的软件包名是 `qemu-system-x86`。

```bash
make -C experiments/x86-boot
make -C experiments/x86-boot run
```

这个工作区的验证使用了本地缓存的 Ubuntu QEMU 10.2.1 和配套模块。在这台机器上也可以直接用下面的启动命令。

```bash
make -C experiments/x86-boot run QEMU="$PWD/.cache/x86-boot-qemu/run"
```

终端显示 `x86: reached C`。打印完，启动汇编停在 `hlt`。用 `Ctrl+C` 结束 QEMU。`run` 把镜像当作只读软盘，从 BIOS 启动，再用 QEMU 的调试控制台把 x86 I/O 端口 `0xe9` 的字节显示在 WSL 终端里。 [QEMU 调试控制台](https://www.qemu.org/docs/master/system/invocation.html)

## 开机后谁执行哪一段

```text
QEMU 运行 SeaBIOS
  → SeaBIOS 从启动盘读取第一个扇区，把 512 字节放到内存 0x7c00
  → CPU 从 _start 开始执行 16 位 boot.S
  → 启动汇编加载 GDT、设置 CR0.PE、远跳转到 32 位代码段
  → 汇编设置 esp 并清零 .bss，然后 call kernel_main
  → main.c 的 kernel_main 逐字节调用 debug_putchar，字符出现在终端
```

GDT 是 x86 的全局描述符表。这里给它一条代码段和一条数据段，两者的基址都是 `0`。设置 `CR0.PE` 开启保护模式，紧随其后的远跳转把代码段寄存器 `CS` 换成 32 位代码段。随后汇编重设数据段和栈段，将 `esp` 指到 `0x7c00`，栈向低地址长。 [本实验 boot.S](boot.S) · [Intel 手册，第 12.9.1 节](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf) · [SeaBIOS 读取启动扇区的实现](https://github.com/coreboot/seabios/blob/master/src/boot.c)

本实验的 C 入口运行在 32 位保护模式。要从同一个 BIOS 起点进入 64 位 C，还需要建立页表、启用分页并进入 x86-64 的 long mode。 [Intel 系统编程手册](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)

## x86 的 linker.ld 在这里负责什么

| 文件或位置 | 内容和用途 |
| --- | --- |
| `build/boot.elf` | `ld` 把 `boot.o` 和 `main.o` 链接成 i386 ELF，保留入口、符号和段布局，方便用 `readelf`、`nm`、`objdump` 看。 |
| `build/boot.bin` | `objcopy -O binary` 从 ELF 导出一个 512 字节的裸镜像。BIOS 读取它，并从加载地址 `0x7c00` 执行首字节。 |
| 内存 `0x7c00` 起 | `linker.ld` 把 `_start` 对应的启动汇编放最前面，后面接 C 编出的指令、常量和初始化数据。 |
| 镜像偏移 `510`、`511` | `SHORT(0xaa55)` 生成磁盘上的字节 `55 aa`，供 BIOS 检查。 |
| 内存 `0x7e00` 起 | `.bss`，给 C 的未显式初始化的静态变量留地址。它从启动扇区之后开始，由汇编清零。 |

`ENTRY(_start)` 记在 ELF 文件头里。这个 BIOS 启动路径读的是 `.bin` 的原始扇区，所以真正让它从 `_start` 跑的是 `_start` 恰好位于第一个字节。链接脚本也限制代码、常量和初始化数据必须放在签名前。 [本实验 linker.ld](linker.ld) · [GNU ld 的 ENTRY](https://sourceware.org/binutils/docs/ld/Entry-Point.html)

可以直接看入口和签名。下面命令仍在 WSL 项目根目录执行。

```bash
readelf -h -S experiments/x86-boot/build/boot.elf
nm -n experiments/x86-boot/build/boot.elf
od -An -tx1 -j 510 -N 2 experiments/x86-boot/build/boot.bin
```

## C 接入和 TinyOS 的共同点

两边都先让启动汇编准备栈和 `.bss`，再调用按目标架构 ABI 编译出来的 `kernel_main`。这里 `main.c` 用 `-m32 -ffreestanding` 编成一个独立对象，再与 `boot.S` 产生的对象一起链接。链接器解析 `call kernel_main`，CPU 跳进去执行的已经是 x86 指令。C 反过来调用汇编的 `debug_putchar` 时，首个参数在返回地址之后，所以汇编用 `4(%esp)` 取出字符。 [本实验 main.c](main.c) · [本实验 Makefile](Makefile)

在 TinyOS 的 RISC-V 路径中，QEMU 使用 OpenSBI，内核链接基址是 `0x80200000`。内核汇编设置 `sp`、清 `.bss`、运行 C++ 全局初始化，再调声明为 `extern "C"` 的 `kernel_main`。`extern "C"` 让 C++ 的入口和汇编使用同一个符号名。x86 实验用普通 C 定义这个符号，省去了 C++ 初始化那一步。 [TinyOS 启动汇编](../../kernel/boot/entry.S) · [TinyOS 链接脚本](../../linker.ld) · [TinyOS C++ 入口](../../kernel/boot/main.cpp)
