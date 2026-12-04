#ifndef TINYOS_LIB_FIXED_SLOTS_HPP
#define TINYOS_LIB_FIXED_SLOTS_HPP

namespace tinyos {

/*
 * 固定容量、稳定地址的纯存储槽。
 *
 * FixedSlots 只负责保存对象并提供边界检查，不负责：
 *   - 槽位是否被占用；
 *   - acquire/release；
 *   - generation 或过期句柄判断。
 *
 * 因此：
 *   FixedSlots 适合作为底层稳定存储；
 *   ResourceSlots 采用类似的稳定槽思路，并自行增加占用状态、
 *   generation 和资源生命周期。
 *
 * 槽对象地址在整个 FixedSlots 生命周期内保持不变，调用方不能在
 * 资源仍被引用时搬移或复制这个容器。at() 返回的 T* 只表示当前槽
 * 地址，不代表槽位有效；有效性必须由上层资源表判断。
 */
template <typename T, int Capacity>
class FixedSlots {
    static_assert(Capacity > 0);

public:
    constexpr FixedSlots() = default;
    FixedSlots(const FixedSlots&) = delete;
    FixedSlots& operator=(const FixedSlots&) = delete;
    FixedSlots(FixedSlots&&) = delete;
    FixedSlots& operator=(FixedSlots&&) = delete;

    [[nodiscard]] constexpr T* at(int index) noexcept {
        return contains(index) ? &slots_[index] : nullptr;
    }

    [[nodiscard]] constexpr const T* at(int index) const noexcept {
        return contains(index) ? &slots_[index] : nullptr;
    }

    // 调用方已验证槽号。
    [[nodiscard]] constexpr T& operator[](int index) noexcept { return slots_[index]; }

    template <typename Predicate>
    [[nodiscard]] constexpr int find_if(int count, Predicate matches) const {
        if (count < 0 || count > Capacity) {
            return -1;
        }
        for (int index = 0; index < count; ++index) {
            if (matches(slots_[index])) {
                return index;
            }
        }
        return -1;
    }

private:
    static constexpr bool contains(int index) noexcept {
        return index >= 0 && index < Capacity;
    }

    T slots_[Capacity]{};
};

}

#endif
