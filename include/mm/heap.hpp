#pragma once

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace tinyos::mm {

/*
 * 内核堆的最小公共接口。
 *
 * 当前实现只有一个由 PMM 提供的 4 KiB arena，因此：
 * - 单次申请不能超过一页；
 * - 没有堆扩容或跨页连续分配；
 * - 返回地址至少按 BuddyArena 的最小块（16 字节）对齐；
 * - 当前只由单一线程上下文调用，调用方不要假设并发安全。
 */

// 在 PMM 已就绪、内核页表可用后调用。已经初始化的堆会被直接复用。
// 初始化失败返回 false；调用方应把它当作启动失败处理。
bool initialize_heap() noexcept;

// 申请 bytes 字节。bytes 的合法范围为 1..PAGE_SIZE；实现会把请求
// 向上取整到二的幂块。成功返回按实际块大小对齐的块起点，失败返回
// nullptr；调用方负责在不再使用时把同一指针交给 kfree()。
void* kmalloc(std::size_t bytes) noexcept;

// 归还 kmalloc() 返回的块起点。nullptr 可直接传入。
// 当前实现会静默忽略越界指针、块内指针和重复释放；调用方仍必须保证
// 只把一次活分配的起点归还一次。
void kfree(void* ptr) noexcept;

// 修改活的原始内存块大小，保留 min(旧请求大小, bytes) 字节。
// ptr 为 nullptr 时申请新块。bytes 为零时归还块。扩容失败保留原块。
[[nodiscard]] void* krealloc(void* ptr, std::size_t bytes) noexcept;

// 申请原始存储。显式传入的 bytes 以字节为单位，调用方负责开始对象寿命。
template <typename T>
[[nodiscard]] T* kmalloc(std::size_t bytes = sizeof(T)) noexcept {
    // 伙伴块按块大小对齐，小请求也要覆盖 T 的对齐要求。
    if (bytes != 0 && bytes < alignof(T)) {
        bytes = alignof(T);
    }
    return static_cast<T*>(tinyos::mm::kmalloc(bytes));
}

// bytes 以字节为单位。需要运行构造或析构的对象应由调用方迁移。
template <typename T>
[[nodiscard]] T* krealloc(T* ptr, std::size_t bytes) noexcept {
    static_assert(__is_trivially_copyable(T), "krealloc requires trivially copyable storage");
    if (bytes != 0 && bytes < alignof(T)) {
        bytes = alignof(T);
    }
    return static_cast<T*>(tinyos::mm::krealloc(static_cast<void*>(ptr), bytes));
}

// 按 sizeof(T) 取块并原地构造。堆耗尽时返回 nullptr，构造不执行。
template <typename T, typename... Args>
[[nodiscard]] T* knew(Args&&... args) noexcept {
    void* storage = tinyos::mm::kmalloc(sizeof(T));
    if (storage == nullptr) {
        return nullptr;
    }
    return ::new (storage) T(std::forward<Args>(args)...);
}

// 销毁 knew() 构造的完整对象，再将同一块内存归还给堆。
template <typename T>
void kdelete(T* ptr) noexcept {
    if (ptr == nullptr) {
        return;
    }
    ptr->~T();
    tinyos::mm::kfree(const_cast<std::remove_cv_t<T>*>(ptr));
}

}
