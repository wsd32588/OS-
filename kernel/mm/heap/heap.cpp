#include "mm/heap.hpp"

#include <cstdint>

#include "lib/kmemory.hpp"
#include "mm/heap/buddyarea.hpp"
#include "mm/physical/pmm.h"
#include "runtime/panic.h"

namespace tinyos::mm {
namespace {

/*
 * 当前 TinyOS 只保留一个启动期内核堆。
 *
 * 这里使用 constinit，避免依赖动态初始化顺序；arena 的元数据在
 * .bss 中零初始化，blocks_[0] 默认是 Free。单页容量和单线程调用
 * 约束见 include/mm/heap.hpp。
 */
constinit BuddyArena g_arena{};

}

BuddyArena::BuddyArena(void* base, std::size_t bytes) noexcept {
    // attach_region performs the actual alignment/capacity validation. The
    // constructor intentionally has no separate failure flag: attached()
    // reports whether the borrowed region was accepted.
    (void)attach_region(base, bytes);
}

bool BuddyArena::attach_region(void* base, std::size_t bytes) noexcept {
    // 只接受一张页首对齐的页。这里不写页内容；PMM 已保证返回页清零，
    // 但 arena 仍然把清零责任留给 attach 的调用方。
    if (attached() || base == nullptr || bytes != kPageSize ||
        reinterpret_cast<std::uintptr_t>(base) % kPageSize != 0) {
        return false;
    }

    base_ = static_cast<std::byte*>(base);

    // 整页初始为一整块空闲空间；之后分配时再按需拆成子树。
    blocks_[0] = BlockState::Free;
    return true;
}

void* BuddyArena::allocate(std::size_t bytes) noexcept {
    // 当前实现不跨页，也不做任意字节大小块；空请求和超过一页的请求
    // 都直接拒绝，避免在上层产生部分映射或部分分配。
    if (!attached() || bytes == 0 || bytes > kPageSize) {
        return nullptr;
    }

    // BuddyArena 只管理二的幂块。把请求向上取整到能容纳它的最小块，
    // 例如 37 字节需要 64 字节块，16 字节最小块会保持 16。
    std::size_t wanted = kMinBlockSize;
    while (wanted < bytes) {
        wanted *= 2;
    }

    // 从整页对应的根节点开始搜索；偏移从页首的 0 开始。
    auto* block = allocate_from(0, 0, kPageSize, wanted);
    if (block != nullptr) {
        const auto offset = static_cast<std::size_t>(block - base_);
        requested_[offset / kMinBlockSize] = static_cast<std::uint16_t>(bytes);
    }
    return block;
}

std::byte* BuddyArena::allocate_from(
    std::size_t node, std::size_t offset,
    std::size_t block_size, std::size_t wanted
) noexcept {
    BlockState& state = blocks_[node];

    // 已作为一次分配交出的节点不能再向下拆；调用方只能释放整个块。
    if (state == BlockState::Used) {
        return nullptr;
    }

    // 节点大小正好等于目标块大小时，整块取走。Split 表示它已经被
    // 拆成子块，即使当前看起来有空闲子块，也不能在这里直接返回父块。
    if (block_size == wanted) {
        if (state == BlockState::Split) {
            return nullptr;
        }
        state = BlockState::Used;
        return base_ + offset;
    }

    // 当前节点比目标大，准备两个半区。Free 父节点第一次被拆分时，
    // 两个子节点从 Free 开始；已经 Split 的父节点保留子节点现有状态。
    const std::size_t left = node * 2 + 1;
    const std::size_t right = left + 1;
    if (state == BlockState::Free) {
        // 父节点只描述区间；真正分配状态从子节点开始记录。
        blocks_[left] = BlockState::Free;
        blocks_[right] = BlockState::Free;
        state = BlockState::Split;
    }

    // 优先使用左半区；左半区没有满足 wanted 的块时才尝试右半区。
    // 每次递归的 offset 与 block_size 必须和节点覆盖的区间保持一致。
    const std::size_t half = block_size / 2;
    if (auto* block = allocate_from(left, offset, half, wanted)) {
        return block;
    }
    return allocate_from(right, offset + half, half, wanted);
}

BuddyArena::Allocation BuddyArena::find_allocation(const void* ptr) const noexcept {
    const auto address = reinterpret_cast<std::uintptr_t>(ptr);
    const auto base_address = reinterpret_cast<std::uintptr_t>(base_);

    // 只接受本页范围内的地址。越界指针和尚未 attach 的 arena 都直接忽略。
    if (!attached() || address < base_address || address - base_address >= kPageSize) {
        return {};
    }

    // 从根节点沿 Split 路径下降，找到包含目标偏移的当前节点。
    // block_start 记录该节点在页内的起点，block_size 是它覆盖的字节数。
    const std::size_t target_offset = address - base_address;
    std::size_t node = 0;
    std::size_t block_start = 0;
    std::size_t block_size = kPageSize;
    while (blocks_[node] == BlockState::Split) {
        block_size /= 2;
        node = node * 2 + 1;
        if (target_offset >= block_start + block_size) {
            ++node;
            block_start += block_size;
        }
    }

    // Used 表示这一整块是一次分配；只有请求的块起点能释放它。
    // 块内指针、未使用节点和重复释放都会在下面被静默拒绝。
    if (blocks_[node] != BlockState::Used || target_offset != block_start) {
        return {};
    }
    return {node, block_start, block_size};
}

void BuddyArena::release(void* ptr) noexcept {
    const auto allocation = find_allocation(ptr);
    if (allocation.capacity == 0) {
        return;
    }
    auto node = allocation.node;
    requested_[allocation.offset / kMinBlockSize] = 0;
    blocks_[node] = BlockState::Free;

    // 释放后逐级向上合并：只有左右两个伙伴块都为空闲时，父节点
    // 才能重新表示一整块；否则保留 Split，继续让子节点记录占用情况。
    while (node != 0) {
        const std::size_t parent = (node - 1) / 2;
        const std::size_t left = parent * 2 + 1;
        if (blocks_[left] != BlockState::Free || blocks_[left + 1] != BlockState::Free) {
            break;
        }
        // 两半都空闲，父块整体空闲；子槽不清理，下一次拆分时会重置。
        blocks_[parent] = BlockState::Free;
        node = parent;
    }
}

bool BuddyArena::resize_in_place(Allocation allocation, std::size_t bytes) noexcept {
    auto [node, offset, capacity] = allocation;
    // 只有左半块能和右边的空闲伙伴合并后仍用原地址，先查清能合并多远。
    while (capacity < bytes && node % 2 == 1 && blocks_[node + 1] == BlockState::Free) {
        node = (node - 1) / 2;
        capacity *= 2;
    }
    if (capacity < bytes) {
        return false;
    }

    while (capacity > kMinBlockSize && bytes <= capacity / 2) {
        blocks_[node] = BlockState::Split;
        node = node * 2 + 1;
        blocks_[node + 1] = BlockState::Free;
        capacity /= 2;
    }
    blocks_[node] = BlockState::Used;
    requested_[offset / kMinBlockSize] = static_cast<std::uint16_t>(bytes);
    return true;
}

void* BuddyArena::reallocate(void* ptr, std::size_t bytes) noexcept {
    if (ptr == nullptr) {
        return allocate(bytes);
    }
    if (bytes == 0) {
        release(ptr);
        return nullptr;
    }
    const auto allocation = find_allocation(ptr);
    if (allocation.capacity == 0 || bytes > kPageSize) {
        return nullptr;
    }
    if (resize_in_place(allocation, bytes)) {
        return ptr;
    }

    void* replacement = allocate(bytes);
    if (replacement == nullptr) {
        return nullptr;
    }
    kmemcpy(replacement, ptr, requested_[allocation.offset / kMinBlockSize]);
    release(ptr);
    return replacement;
}

bool initialize_heap() noexcept {
    // 启动阶段可能被重复调用；已经登记的页继续复用，不能再次向 PMM
    // 取页，否则会泄漏一页并让两个调用方看到不同的 arena。
    if (g_arena.attached()) {
        return true;
    }

    // 当前版本只申请一页作为整个内核堆。页来自 PMM，因此初始化必须
    // 发生在 PMM 和内核页表都可用之后。
    void* page = pmm_alloc_page();
    if (page == nullptr) {
        return false;
    }

    // The page is already available, so construct the arena directly instead
    // of creating an empty arena and attaching it in a second step.
    ::new (static_cast<void*>(&g_arena)) BuddyArena(page, PAGE_SIZE);
    if (g_arena.attached()) {
        return true;
    }

    // The arena rejected the page and does not own it; return it to the PMM.
    // A failed return means PMM bookkeeping and the caller disagree, so do not
    // continue boot with an inconsistent allocator.
    if (pmm_free_page(page) != 0) {
        PANIC_KERNEL("could not return rejected kernel heap page");
    }
    return false;
}

void* kmalloc(std::size_t bytes) noexcept {
    // 公共入口不在这里重复实现伙伴算法；所有状态由 g_arena 持有，
    // 未来增加多个 arena 时应在这里选择并记录所属区域。
    return g_arena.allocate(bytes);
}

void kfree(void* ptr) noexcept {
    // nullptr 由 BuddyArena::release 统一处理；不要在入口另设分支，
    // 保持分配器和公共接口对空指针的行为一致。
    g_arena.release(ptr);
}

void* krealloc(void* ptr, std::size_t bytes) noexcept {
    return g_arena.reallocate(ptr, bytes);
}

}
