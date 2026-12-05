# B62 内核字节操作与堆块重分配

2026-12-06，实现及固定 P0 通过。

## 接口和调用位置

| 接口 | 用法 |
| --- | --- |
| `tinyos::kmemcpy(dst, src, bytes)` | 复制不同范围的字节，返回与 `dst` 同类型的指针。 |
| `tinyos::kmemmove(dst, src, bytes)` | 移动字节，源和目标可以重叠。目标压住源的后半段时从尾部往前复制。 |
| `tinyos::kmemset(dst, value, bytes)` | 用 `value` 的低 8 位填充指定数量的字节。 |
| `tinyos::mm::krealloc(ptr, bytes)` | 调整原始堆块大小。保留旧请求与新请求共有的字节，失败时原块仍可用。 |

`kmemcpy`、`kmemmove` 和 `kmemset` 保留目标指针类型，长度始终以字节为单位。复制和填充借用现有 C 基础实现。带类型的 `krealloc` 用于可按字节搬移的数据，所需对齐由类型决定。需要构造或析构的对象用自己的迁移逻辑。 [字节接口](../../include/lib/kmemory.hpp) · [堆接口](../../include/mm/heap.hpp)

第一批接线包括加载器的文件内容复制和补零、内置文件读取、块缓存、磁盘文件缓冲区和 VirtIO DMA 缓冲区。`KString` 的字符串复制沿用 `kcstrcpy` 的末尾补零语义。 [加载器](../../kernel/loader/user_image.cpp) · [块缓存](../../kernel/storage/block_cache.cpp) · [VirtIO](../../kernel/drivers/virtio_block.cpp)

## `krealloc` 怎样保住旧块

`BuddyArena::allocate()` 现在按块起点记住原始请求字节数。伙伴树仍用块容量判断能否分配或合并。比如申请 17 字节会得到 32 字节容量，搬家时以记录的请求大小为准。

`reallocate()` 首先检查块起点。缩小时从原块拆出可用的右半块。增长时先向上检查能否合并空闲的右伙伴，全部检查完再改树。原地增长不可行时，先申请新块并复制旧内容，最后才释放旧块。空指针按新分配处理，大小为零时释放并返回空。 [伙伴堆实现](../../kernel/mm/heap/heap.cpp)

```cpp
if (auto* larger = tinyos::mm::krealloc(buffer, 128)) {
    buffer = larger;
}
```

在这次 `krealloc` 失败时，`buffer` 仍保存原地址。当前堆仍是一页，单次分配的容量上限是 4096 字节。

## 验收

- RISC-V 挂盘构建和 4 项宿主 CTest 通过。宿主检查了两种重叠方向、按字节填充、原地扩缩、搬移、失败保留、块内指针拒绝和整页回收。 [构建日志](../../.cache/kernel-memory-z79EfX/user-build.log) · [宿主日志](../../.cache/kernel-memory-z79EfX/host.log)
- 隔离 QEMU 的堆探针验证了原地增长、搬移及失败保留。挂可写磁盘后，现有 shell 执行 `ls /disk` 和 `/disk/matvec`，专用 worker 通过文件 syscall 创建并写入 `/disk/memtest`，随后用现有输入重定向读回。 [串口日志](../../.cache/kernel-memory-z79EfX/probe-serial.log)
- 27 项进程回归和两个 QEMU 回滚探针通过。 [进程回归](../../.cache/process-regression/20261206-002556-4/results.json) · [回滚日志](../../.cache/kernel-memory-z79EfX/rollback.log)
