#ifndef TINYOS_LIB_RESOURCE_SLOTS_HPP
#define TINYOS_LIB_RESOURCE_SLOTS_HPP

#include <array>
#include <cstddef>
#include <cstdint>

namespace tinyos {


template <typename Tag>
struct ResourceId {
    static constexpr std::uint32_t kInvalidIndex = 0xffff'ffffU;
    std::uint32_t index{kInvalidIndex};
    std::uint32_t generation{};
};
/*
 * 固定容量资源槽位表。
 *
 * 目标：
 *   给进程、线程、Bind、打开文件等对象提供稳定槽位，避免把裸指针
 *   长期保存在多个模块里。槽对象地址在整个生命周期内不变；调用方
 *   通过带 generation 的句柄引用槽位，而不是直接传 T*。
 *
 * 它负责：
 *   - 编译期固定容量 Capacity；
 *   - 槽位占用/空闲状态；
 *   - acquire/release；
 *   - 稳定槽号和 generation；
 *   - 识别越界句柄、重复释放、过期句柄。
 *
 * 它不负责：
 *   - T 对象内部的引用计数（例如 OpenFile 被多个 FD 同时引用）；
 *   - 进程与 Bind 的绑定关系；
 *   - 线程是否仍在运行；
 *   - 文件偏移、调度状态等资源语义。
 *
 * 这些语义由所属模块负责。例如：
 *   ResourceSlots<Bind, N> 只回答“这个 Bind 槽是否有效”；
 *   Bind/Process 层回答“这个 Process 还能不能继续使用该 Bind”；
 *   FD/OpenFile 层回答“最后一个引用什么时候释放”。
 *
 * 计划中的基本接口（实现时建议再加一个 Tag 模板参数，避免 BindId、
 * ThreadId、OpenFileId 互相误传）：
 *
 *   template <typename Tag> struct ResourceId { ... };
 *   using Id = ResourceId<Tag>;
 *   Status acquire(Id& out) noexcept;
 *   Status release(Id id) noexcept;
 *   T* get(Id id) noexcept;
 *   bool valid(Id id) const noexcept;
 *
 * 约定：
 *   - acquire 失败时不得修改 out；
 *   - release 失败时不得修改槽位或 generation；
 *   - get 返回的 T* 只用于短期借用，不能跨模块长期保存；
 *   - release 后旧句柄必须失效；
 *   - 槽位被重新分配后，旧 generation 的句柄不能访问新对象。
 *
 * 后续实现建议使用：
 *   - std::array<T, Capacity> 保存稳定对象；
 *   - occupied_[i] 表示槽位是否有效；
 *   - free list 连接空闲槽；
 *   - generation_[i] 在 release 时递增，检测 ABA/悬空句柄；
 *   - 不引入内核堆、异常或 RTTI。
 *
 * 冲突的归属：
 *   - 槽满、越界、重复释放、过期句柄：由 ResourceSlots 检测；
 *   - 同一资源被错误绑定给两个进程：由 Process/Bind 检测；
 *   - 最后一个 FD 引用何时释放：由 FileDescriptorTable/OpenFile 检测；
 *   - 多线程并发访问：等真正出现并发需求时再加锁或事件同步。
 *
 * 当前状态：
 *   这个类目前只是占位声明，模板还只有 T 和 Capacity，尚未加入槽存储、
 *   free list、generation 和具体方法。先保留清晰接口，后续用宿主测试
 *   验证槽位生命周期，再接入 Bind/Process，避免直接把半成品资源路径
 *   接进调度器。
 */
template <typename T, typename Tag, std::size_t Capacity>
class ResourceSlots {
    static_assert(Capacity > 0);
    static_assert(Capacity <= ResourceId<Tag>::kInvalidIndex);

public:
    using Id = ResourceId<Tag>;
    enum class Status {
        Ok,
        NoSpace,
        InvalidHandle,
        AlreadyReleased,
        StaleHandle,
    };
    constexpr ResourceSlots() = default;
    ResourceSlots(const ResourceSlots&) = delete;
    ResourceSlots& operator=(const ResourceSlots&) = delete;
    ResourceSlots(ResourceSlots&&) = delete;
    ResourceSlots& operator=(ResourceSlots&&) = delete;
    // 槽内对象常驻。调用者负责在取得新槽后初始化资源内容。
    [[nodiscard]] Status acquire(Id& out) noexcept {
        for (std::size_t index = 0; index < Capacity; ++index) {
            Slot& slot = slots_[index];
            if (slot.occupied) {
                continue;
            }
            slot.occupied = true;
            out = Id{static_cast<std::uint32_t>(index), slot.generation};
            return Status::Ok;
        }
        return Status::NoSpace;
    }
    [[nodiscard]] Status release(Id id) noexcept {
        if (id.index >= Capacity) {
            return Status::InvalidHandle;
        }
        Slot& slot = slots_[id.index];
        if (!slot.occupied) {
            return Status::AlreadyReleased;
        }
        if (slot.generation != id.generation) {
            return Status::StaleHandle;
        }
        slot.occupied = false;
        ++slot.generation;
        return Status::Ok;
    }
    [[nodiscard]] T* get(Id id) noexcept {
        return valid(id) ? &slots_[id.index].value : nullptr;
    }
    [[nodiscard]] const T* get(Id id) const noexcept {
        return valid(id) ? &slots_[id.index].value : nullptr;
    }
private:
    struct Slot {
        T value{};
        std::uint32_t generation{};
        bool occupied{};
    };
    bool valid(Id id) const noexcept {
        if (id.index >= Capacity) {
            return false;
        }
        const Slot& slot = slots_[id.index];
        return slot.occupied && slot.generation == id.generation;
    }
    std::array<Slot, Capacity> slots_{};
};

}

#endif
