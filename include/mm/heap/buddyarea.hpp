#pragma once

#include <cstddef>
#include <cstdint>

namespace tinyos::mm {

/*
 * 单页伙伴分配器。
 *
 * 调用方通过 attach_region() 借给 BuddyArena 一张页首对齐的 4 KiB 页。
 * 分配器不拥有这张页，也不会把它清零；页必须活到 arena 不再使用为止。
 *
 * 页内按 16 字节最小块递归二分。状态树用数组保存：
 * - 节点 0 表示整页；
 * - 节点 n 的左/右子节点是 2n+1、2n+2；
 * - Free  表示该节点覆盖的整个区间空闲；
 * - Split 表示该区间已拆开，子节点状态有效；
 * - Used  表示该节点正好对应一次已交给调用方的分配。
 *
 * 所有元数据都放在 BuddyArena 对象里，用户数据区不写块头，所以
 * 分配返回的地址不会额外偏移，也不会覆盖调用方数据。
 */
class BuddyArena {
public:
    BuddyArena() noexcept = default;

    // Attach a borrowed page while constructing. attached() reports whether
    // the alignment and size checks accepted the region.
    explicit BuddyArena(void* base, std::size_t bytes) noexcept;

    BuddyArena(const BuddyArena&) = delete;
    BuddyArena& operator=(const BuddyArena&) = delete;

    // 借入一张页首对齐的 4 KiB 页。当前只接受 bytes == kPageSize；
    // 不复制、不清零，也不接管页的所有权。一个 arena 只能登记一次。
    bool attach_region(void* base, std::size_t bytes) noexcept;
    [[nodiscard]] bool attached() const noexcept { return base_ != nullptr; }

    // 申请 bytes 字节；内部向上取整到 16/32/.../4096 的二的幂块。
    // 成功返回页内块起点，失败返回 nullptr。
    void* allocate(std::size_t bytes) noexcept;
    void* reallocate(void* ptr, std::size_t bytes) noexcept;

    // 归还 allocate() 返回的块起点。释放成功后把可合并的伙伴块
    // 逐级合回父节点；无效指针、块内指针和重复释放会被忽略。
    void release(void* ptr) noexcept;

private:
    enum class BlockState : unsigned char { Free, Split, Used };

    static constexpr std::size_t kPageSize = 4096;
    static constexpr std::size_t kMinBlockSize = 16;

    // 256 个 16 字节叶块需要 256 个叶子节点和 255 个祖先节点，
    // 因此树的状态数组共有 511 个槽。
    static constexpr std::size_t kNodeCount =
        2 * (kPageSize / kMinBlockSize) - 1;

    struct Allocation {
        std::size_t node{};
        std::size_t offset{};
        std::size_t capacity{};
    };

    // 只在当前块的区间内递归搜索一个满足 wanted 的空闲块。
    // node 是 blocks_ 下标；offset 从页首算起；block_size 是当前
    // 节点覆盖的字节数；wanted 已经是对齐后的二的幂大小。
    std::byte* allocate_from(std::size_t node, std::size_t offset,
                              std::size_t block_size, std::size_t wanted) noexcept;
    [[nodiscard]] Allocation find_allocation(const void* ptr) const noexcept;
    bool resize_in_place(Allocation allocation, std::size_t bytes) noexcept;

    std::byte* base_{};                 // 借用的页首；nullptr 表示尚未登记。
    BlockState blocks_[kNodeCount]{};   // 伙伴树状态，不进入用户数据区。
    std::uint16_t requested_[kPageSize / kMinBlockSize]{}; // 以块起点为下标的请求大小。
};

}
