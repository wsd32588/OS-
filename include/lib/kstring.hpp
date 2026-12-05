#pragma once

#include <cstddef>

#include "lib/kstring_view.hpp"

namespace tinyos {

class KString {
public:
    KString() noexcept = default;
    explicit KString(const char* text) noexcept;
    KString(const char* data, std::size_t size) noexcept;
    ~KString() noexcept;

    KString(const KString&) = delete;
    KString& operator=(const KString&) = delete;

    // Direct construction can fail on an exhausted heap. A valid empty string has size zero.
    [[nodiscard]] bool valid() const noexcept { return valid_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] const char* c_str() const noexcept;

    // The view is borrowed until the next successful assignment or destruction.
    [[nodiscard]] KStringView view() const noexcept;

    // On failure the current contents and validity are preserved.
    [[nodiscard]] bool assign(const char* text) noexcept;
    [[nodiscard]] bool assign(KStringView source) noexcept;

private:
    char* data_{};
    std::size_t size_{};
    bool valid_{true};
};

}
