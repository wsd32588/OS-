#pragma once

#include <cstddef>

#include "lib/kcstring.hpp"

namespace tinyos {
class KStringView {
private:
    const char* data_{};
    std::size_t size_{};

public:
    constexpr KStringView() noexcept = default;
    constexpr KStringView(const char* data, std::size_t size) noexcept :
        data_(data), size_(size){}

    [[nodiscard]]
    static constexpr KStringView from_c_string(const char* text) noexcept {
        return {text, kcstrlen(text)};
    }

    [[nodiscard]]
    constexpr const char* data() const noexcept {
        return data_;
    }
    [[nodiscard]]
    constexpr std::size_t size() const noexcept {
        return size_;
    }

    [[nodiscard]]
    constexpr bool operator==(KStringView other) const noexcept {
        if (size_ != other.size_) {
            return false;
        }
        for (std::size_t i = 0; i < size_; ++i) {
            if (data_[i] != other.data_[i]) {
                return false;
            }
        }

        return true;
    }
};
}
