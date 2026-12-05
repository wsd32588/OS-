#include "lib/kstring.hpp"

#include <limits>

#include "lib/kcstring.hpp"
#include "mm/heap.hpp"

namespace tinyos {

KString::KString(const char* text) noexcept {
    valid_ = assign(text);
}

KString::KString(const char* data, std::size_t size) noexcept {
    valid_ = assign(KStringView{data, size});
}

KString::~KString() noexcept {
    mm::kfree(data_);
}

const char* KString::c_str() const noexcept {
    return data_ != nullptr ? data_ : "";
}

KStringView KString::view() const noexcept {
    return {c_str(), size_};
}

bool KString::assign(const char* text) noexcept {
    return text != nullptr && assign(KStringView::from_c_string(text));
}

bool KString::assign(KStringView source) noexcept {
    const std::size_t length = source.size();
    if (length == 0) {
        mm::kfree(data_);
        data_ = nullptr;
        size_ = 0;
        valid_ = true;
        return true;
    }
    if (source.data() == nullptr || length == std::numeric_limits<std::size_t>::max()) {
        return false;
    }

    char* candidate = mm::kmalloc<char>(length + 1);
    if (candidate == nullptr) {
        return false;
    }

    // The source may borrow the old buffer, so finish copying before freeing it.
    kcstrcpy(source.data(), candidate, length);
    mm::kfree(data_);
    data_ = candidate;
    size_ = length;
    valid_ = true;
    return true;
}

}
