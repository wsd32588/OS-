# TinyOS 文件系统入门

更新：2026-11-26

这份文档不按源码顺序讲文件系统，而是先建立一张“概念地图”。

目标：看完后你知道

```text
超级块是干什么的
bitmap 是干什么的
inode 到底是什么
目录项和 inode 什么关系
为什么需要 block cache
FD / OpenFile / offset 分别记什么
一次 open/read/write 到底经过哪些扇区
```

> 本文用 B51 的镜像和代码作例子。
> 具体验收和实现细节仍以对应 BATCH 文档和源码为准。

---

## 1. 一句话理解文件系统

磁盘本身只会做两件事：

```text
读第 N 个扇区
写第 N 个扇区
```

它不知道什么是文件名、目录、路径、文件大小。

文件系统是在扇区上建立的一套账本，让内核可以回答：

```text
/disk/app 是哪一个文件？
它有多大？
它的内容从哪个扇区开始？
哪些扇区已经被占用？
用户现在读到第几个字节？
```

所以：

> **文件系统 = 给扇区建立名字、身份、分配和访问位置的一套账本。**

---

## 2. 仓库比喻

把磁盘想成一个仓库：

| 文件系统结构 | 仓库比喻 | 解决的问题 |
|---|---|---|
| 超级块 | 仓库平面图 | 哪个区域是 inode 表，哪个区域放数据 |
| inode bitmap | inode 档案卡占用表 | 哪些 inode 已经被使用 |
| data bitmap | 货架占用表 | 哪些数据扇区已经被使用 |
| inode | 文件档案卡 | 文件类型、大小、内容起点 |
| 目录项 | 目录索引卡 | 名字对应哪张档案卡 |
| 数据扇区 | 真正的货物 | 文件内容 |
| block cache | 办公桌 | 一次摊开一个扇区，避免重复搬货 |
| OpenFile / FD | 借阅单 | 借的是哪张档案卡，看到第几页 |

一个文件不是单独一张卡，而是：

```text
目录项（名字 -> 编号）
  + inode（编号 -> 元数据 / 数据位置）
  + 数据扇区（真正内容）
```

---

## 3. 四个核心概念

### 3.1 扇区：磁盘的最小读写单位

TinyOS 磁盘扇区固定：

```text
1 sector = 512 字节
```

注意区分：

```text
内存页 = 4096 字节
磁盘扇区 = 512 字节
```

`BlockCache` 和 VirtIO 驱动按 512 字节扇区工作；
用户程序看到的是“文件字节偏移”，不是扇区号。

---

### 3.2 超级块：磁盘布局

超级块固定位于：

```text
设备扇区 0
```

TinyOS 的超级块前 7 个字段都是小端 `u32`：

```text
magic
version
total_sectors
inode_bitmap_sectors
inode_table_sectors
data_bitmap_sectors
data_sectors
```

B42/B51 的 128 扇区样例布局是：

```text
扇区 0        : superblock
扇区 1        : inode bitmap
扇区 2..5     : inode table
扇区 6        : data bitmap
扇区 7..127   : data 区
```

超级块解码后得到 `SuperblockLayout`：

```cpp
struct SuperblockLayout {
    uint32_t total_sectors;
    SectorRange inode_bitmap;
    SectorRange inode_table;
    SectorRange data_bitmap;
    SectorRange data;
};
```

后面的 inode、bitmap、目录、文件读取都使用这个布局，不会到处硬编码“扇区 2”“扇区 7”。

---

### 3.3 bitmap：哪些位置已经用了

位图一位表示一个对象：

```text
bit = 1 -> 已占用
bit = 0 -> 空闲
```

TinyOS 有两张位图：

#### inode bitmap

```text
bit i 对应 inode i
```

例如：

```text
bit 0  = 根目录 inode 0
bit 17 = hello
bit 19 = app
bit 20 = bad
```

#### data bitmap

```text
bit i 对应 data 区第 i 个扇区
```

data 区从扇区 7 开始，所以：

```text
bit 0 -> 设备扇区 7
bit 1 -> 设备扇区 8
bit 2 -> 设备扇区 9
```

B51 中：

```text
app 从扇区 9 开始，占了 35 个扇区
bad 在扇区 44
```

对应 data bitmap 的 bit 2 到 bit 37 被占用。

---

### 3.4 inode：文件的档案卡

inode 是文件系统里最重要的概念之一。

一句话：

> **inode 是文件的元数据记录，不是文件名，也不是文件内容。**

TinyOS 的 inode 记录固定 32 字节：

```text
offset 0  u32 kind         1 = 普通文件，2 = 目录
offset 4  u32 size_bytes   文件或目录长度
offset 8  u32 data_sector  内容起始扇区
offset 12..31              保留，必须为 0
```

例如：

```text
inode 19:
  kind        = 1       普通文件
  size_bytes  = 17792
  data_sector = 9
```

意思是：

```text
app 有 17792 字节
内容从设备扇区 9 开始
```

inode 不保存：

```text
文件名 "app"
文件路径 "/disk/app"
文件内容本身
```

---

### 3.5 目录项：名字到 inode 编号

目录内容不是 inode 表，而是由 32 字节目录项组成：

```text
[0, 28)  文件名，NUL 填充
[28, 32) 目标 inode 编号，小端 u32
```

例如扇区 7：

```text
hello-old -> inode 18
hello     -> inode 17
app       -> inode 19
bad       -> inode 20
```

所以：

```text
目录项回答：名字 "app" 对应哪个 inode？
inode 回答：  这个 inode 的文件多大、内容从哪开始？
```

---

## 4. inode 编号怎么变成磁盘位置

inode 表不是一整块“按字节直接索引”的数组，而是按扇区组织：

```text
每个 inode 记录 32 字节
每个扇区 512 字节
512 / 32 = 每扇区 16 条 inode
```

所以：

```text
inode_id 在 inode 表内的扇区偏移 = inode_id / 16
inode_id 在扇区内的字节偏移   = (inode_id % 16) * 32
```

B51 例子：

```text
inode_table.start_sector = 2

inode 19:
  19 / 16 = 1
  -> 表内第 2 个扇区，即设备扇区 2 + 1 = 3
  19 % 16 = 3
  -> 扇区内偏移 3 * 32 = 96

inode 20:
  20 / 16 = 1
  -> 设备扇区 3
  20 % 16 = 4
  -> 扇区内偏移 4 * 32 = 128
```

代码里对应：

```cpp
locate_disk_inode(layout, inode_id, location)
```

它不读盘，只计算：

```cpp
location.sector
location.byte_offset
```

真正读扇区由 `read_disk_file_inode()` 或目录查找完成。

---

## 5. 一次读 `/disk/app` 的完整路径

B51 样例：

```text
根 inode 0:
  kind        = 2
  size_bytes  = 128
  data_sector = 7

目录数据在扇区 7:
  hello-old -> 18
  hello     -> 17
  app       -> 19
  bad       -> 20

inode 19:
  kind        = 1
  size_bytes  = 17792
  data_sector = 9
```

### 步骤 1：读超级块

```text
读扇区 0
decode_superblock()
得到布局：
  inode table [2, 6)
  data [7, 128)
```

### 步骤 2：读根目录 inode

```text
根目录固定 inode 0
inode 0 在扇区 2，偏移 0
读扇区 2
decode_disk_directory_inode()
得到 size=128, data_sector=7
```

### 步骤 3：读根目录数据

```text
读扇区 7
扫描前 128 字节
找到 "app" -> 19
```

### 步骤 4：读 inode 19

```text
inode 19 在扇区 3，偏移 96
读扇区 3
decode_disk_inode()
得到 size=17792, data_sector=9
```

### 步骤 5：创建 OpenFile

`open("/disk/app")` 返回 FD，内核内部保存：

```text
OpenFile:
  kind      = Disk
  inode_id  = 19
  offset    = 0
  access    = ReadOnly
```

FD 不是 inode 编号，也不是路径：

```text
fd 3 -> OpenFile(inode 19, offset 0)
```

### 步骤 6：read

```text
read(fd 3, destination, length)
  -> read_disk_file_at(cache, layout, inode=19, offset, destination)
```

它会：

```text
1. 重新读 inode 19，得到当前 size/data_sector
2. 检查 EOF
3. 按文件偏移计算扇区：
     设备扇区 = data_sector + 文件偏移 / 512
     扇区内偏移 = 文件偏移 % 512
4. 读需要的扇区
5. 复制到内核缓冲区
6. user_copy_to 给用户
7. 成功后 commit_read，推进 OpenFile.offset
```

所以：

```text
路径只用于 open
open 之后 FD 只依赖 OpenFile
read 之后偏移由 OpenFile 记录
```

---

## 6. 一次创建并写 `/disk/new` 的完整路径

写文件比读多了两个问题：

```text
1. 需要一个空闲 inode
2. 需要一个空闲数据扇区
```

B49/B46 的样例写入：

```text
source = 54 00 4f 53 0a
长度 = 5
```

### 创建空文件

```text
1. 查 inode bitmap，分配 inode 1
2. 初始化 inode 1：
     kind        = 1
     size_bytes  = 0
     data_sector = 0
3. 根目录追加目录项：
     "new" -> inode 1
4. 更新根 inode 的 size_bytes：
     64 -> 96
```

对应写扇区：

```text
1 -> 2 -> 7 -> 2
```

分别是：

```text
1  inode bitmap
2  inode 表扇区
7  目录数据扇区
2  根 inode 所在扇区，更新目录长度
```

### 首次写入

```text
1. 查 data bitmap，分配空闲数据扇区 9
2. 准备完整 512 字节数据扇区：
     前 5 字节 = source
     后面 507 字节 = 0
3. 写数据扇区 9
4. 更新 inode 1：
     size_bytes  = 5
     data_sector = 9
```

对应写扇区：

```text
6 -> 9 -> 2
```

分别是：

```text
6  data bitmap
9  数据扇区
2  inode 表扇区，更新 size/data_sector
```

### 写回顺序为什么重要

```text
先 bitmap -> 表示资源已占用
再数据   -> 内容已存在
最后 inode -> 才把新文件长度/数据位置发布出去
```

如果先发布 inode，再写数据，中途失败就可能出现：

```text
inode 说文件有 5 字节
但数据扇区还没写
```

---

## 7. 为什么需要 block cache

磁盘是扇区设备，但读一个 inode 需要：

```text
读 inode 表扇区
从扇区中截 32 字节
```

如果不缓存，每次读 inode 都要访问磁盘。

`BlockCache` 当前只有一个槽：

```text
data_[512]
sector_
valid_
dirty_
```

它像一个一次只能摊开一个箱子的办公桌：

```text
命中：同一个扇区，直接从 data_ 复制
未命中：换一块，必要时先把脏槽写回
```

限制：

```text
一次只能缓存一个扇区
读/写接口必须传完整 512 字节
单 hart 串行使用
```

### 为什么写完要 invalidate

正式挂载时有一个长期读缓存：

```text
g_disk_cache
```

B45/B46 写盘时使用临时缓存。
写完后，长期缓存里可能还有旧的 inode 扇区，例如：

```text
size_bytes = 0
```

所以必须让干净槽失效：

```text
invalidate_clean()
```

下次读会重新从磁盘读取最新 inode。

---

## 8. FD / OpenFile / 偏移

三个东西不要混：

| 概念 | 作用 |
|---|---|
| 路径 `/disk/app` | 用来查找文件 |
| inode 编号 19 | 文件的身份 |
| FD 3 | 进程 FD 表里的下标 |
| OpenFile | 打开对象：inode + 访问模式 + 当前偏移 |
| 文件偏移 | 用户当前读到文件第几个字节 |
| 设备扇区 | 磁盘上的物理位置 |

例子：

```text
fd 3 -> OpenFile:
          inode_id = 19
          offset   = 512
          access   = ReadOnly
```

表示：

```text
这个 FD 打开的是 inode 19
下一个用户字节从文件偏移 512 开始
```

`fork` 会让子进程继承 FD，共享同一个 `OpenFile` 和偏移。
`dup2` 也让两个 FD 指向同一个 `OpenFile`。
独立 `open` 会创建新的 `OpenFile`，各自从偏移 0 开始。

---

## 9. 为什么 `ls` 能列出 `bad`，执行却失败

`ls /disk`：

```text
读根 inode
读目录数据
检查：
  名字是否合法
  inode 编号是否在 inode 表范围内
```

它**不读目标 inode 的内容，也不读文件数据，更不检查 ELF**。

所以目录项：

```text
bad -> inode 20
```

只要编号 20 在 inode 表范围内，`ls` 就会列出 `bad`。

`exec /disk/bad`：

```text
读目录 -> 找到 inode 20
读 inode 20 -> 得到 size=512, data_sector=44
读 bad 文件内容
user_elf_parse 检查 ELF 头、程序头、段大小
```

B51 的 `bad` 是一个截断的 ELF，段内容超出文件末尾，所以解析失败。

一句话：

> **`ls` 只检查目录项；`exec` 才检查文件内容和 ELF。**

---

## 10. 为什么 `ghost` 不显示

B52 镜像中，根目录 inode 的：

```text
size_bytes = 128
```

所以有效目录项只有：

```text
128 / 32 = 4 条
index 0..3
```

`ghost` 被放在：

```text
扇区 7，偏移 128
```

也就是第 5 条目录项的位置，但根目录只声明了 4 条。

枚举时：

```text
index 4
-> index >= size_bytes / 32
-> 返回 0，目录结束
```

如果实现先判断 `index >= count` 再读目录数据扇区，那么读到末尾时只访问：

```text
扇区 2：根 inode
```

不会访问扇区 7 的 `ghost` 区域。

---

## 11. 代码地图

| 概念/动作 | 头文件 | 实现 |
|---|---|---|
| 超级块布局 | `include/storage/superblock.hpp` | `kernel/storage/superblock.cpp` |
| inode bitmap / data bitmap | `include/storage/data_bitmap.hpp` | `kernel/storage/data_bitmap.cpp` |
| inode 定位/解码 | `include/storage/disk_inode.hpp` | `kernel/storage/disk_inode.cpp` |
| 根目录查找/创建 | `include/storage/disk_directory.hpp` | `kernel/storage/disk_directory.cpp` |
| 按 inode 读/写普通文件 | `include/storage/disk_file.hpp` | `kernel/storage/disk_file.cpp` |
| 单槽块缓存 | `include/storage/block_cache.hpp` | `kernel/storage/block_cache.cpp` |
| 路径分派与文件服务 | `include/fs/file_service.hpp` | `kernel/fs/file_service.cpp` |
| OpenFile / FD 池 | `include/fs/open_file.hpp` | `kernel/fs/open_file.cpp` |
| FD 表 | `include/fs/file_descriptor_table.hpp` | `kernel/fs/file_descriptor_table.cpp` |
| 文件系统调用 | `include/fs/file_syscall.hpp` | `kernel/fs/file_syscall.cpp` |
| VirtIO 块设备 | `include/drivers/virtio_block.hpp` | `kernel/drivers/virtio_block.cpp` |

推荐阅读顺序：

```text
1. superblock
2. data_bitmap
3. disk_inode
4. disk_directory
5. disk_file
6. block_cache
7. open_file
8. file_descriptor_table
9. file_service
10. file_syscall
```

---

## 12. BATCH38–B52 在补什么

| 批次 | 增加的能力 |
|---|---|
| B38 | 读超级块、校验磁盘布局 |
| B39 | 数据位图分配/释放 |
| B40 | 按编号定位和解码 inode |
| B41 | 按 inode 读普通文件 |
| B42 | 根目录按名字查找 inode |
| B43 | 初始化空文件 inode |
| B44 | 从 inode 位图分配编号 |
| B45 | 创建空文件、追加目录项 |
| B46 | 给空文件首次写入数据和 inode |
| B47 | 用用户 FD 只读打开磁盘文件 |
| B48 | shell 输入重定向读磁盘文件 |
| B49 | 用户态创建并首次写入 |
| B50 | 跨扇区读取普通文件 |
| B51 | 从磁盘执行用户 ELF |
| B52 | 可选的 `ls /disk` 目录枚举 |

它们不是 15 个独立功能，而是同一条链上的 15 个步骤：

```text
扇区
 -> 超级块
   -> inode/bitmap
     -> 目录项
       -> 数据扇区
         -> FD
           -> shell/exec
```

---

## 13. 最小心智模型

只记住下面四层：

```text
1. 布局层
   superblock：inode 表在哪，data 区在哪

2. 分配层
   inode bitmap：哪个 inode 空闲
   data bitmap：哪个数据扇区空闲

3. 身份/寻址层
   inode：文件多大，内容从哪个扇区开始
   目录项：名字对应哪个 inode

4. 访问层
   block cache：缓存最近一个扇区
   OpenFile/FD：保存 inode 编号、访问权限、当前偏移
   file_service：把 /disk/<name> 变成 inode 和 OpenFile
```

一句话总结：

> **超级块告诉你仓库怎么分区；bitmap 告诉你哪些格子空了；inode 是文件档案卡；目录项是名字索引；数据扇区是货物；block cache 是办公桌；FD 是借阅单。**

---

## 14. 常见误解

### “inode 是文件吗？”

不是。
inode 是文件的元数据记录；文件内容在数据扇区里。

### “inode 编号就是数据扇区号吗？”

不是。
inode 编号是 inode 表里的下标；数据扇区号在 inode 的 `data_sector` 字段里。

### “目录里存的是文件内容吗？”

不是。
目录里存的是目录项：名字 + inode 编号。

### “文件路径存在 inode 里吗？”

不存。
路径由目录项一级级解析；inode 不知道自己的名字。

### “文件偏移是扇区号吗？”

不是。
文件偏移是用户视角的字节位置；内核用 `offset / 512` 算出扇区偏移。

### “空文件的 data_sector 为什么是 0？”

空文件没有数据扇区。
TinyOS 约定：

```text
size_bytes == 0 -> data_sector == 0
```

### “为什么 512 字节限制总出现？”

因为磁盘扇区是 512 字节。
B50 后普通文件可以跨多个连续扇区；但单次读取的暂存区仍有 512 字节上限。

---

## 15. 学到这里就够了

如果你能回答下面几个问题，文件系统主干就懂了：

```text
1. 目录项和 inode 分别存什么？
2. inode 19 在 inode 表的哪个扇区、哪个偏移？
3. 读 /disk/app 要经过哪些扇区？
4. 创建 /disk/new 为什么要写 bitmap、inode、目录和根 inode？
5. 为什么写完要 invalidate block cache？
6. FD 和 inode 编号、文件偏移分别是什么？
7. ls 为什么能列出 bad，而 exec bad 会失败？
```

答不出来时，回到本文第 3、5、6、8 节。
