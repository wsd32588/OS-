#pragma once

#include <cstdint>

namespace tinyos::err {

// 0 表示成功，-1 表示通用错误，其他负值由各模块定义。
template <typename Tag>
class [[nodiscard]] ErrorCode {
public:
    using value_type = std::int32_t;

    explicit constexpr ErrorCode(value_type code) noexcept : code_(code) {}

    static constexpr ErrorCode ok() noexcept { return ErrorCode{0}; }
    static constexpr ErrorCode generic_error() noexcept { return ErrorCode{-1}; }

    [[nodiscard]] constexpr bool is_ok() const noexcept { return code_ == 0; }
    [[nodiscard]] constexpr bool is_error() const noexcept { return !is_ok(); }
    [[nodiscard]] constexpr value_type code() const noexcept { return code_; }

    constexpr bool operator==(const ErrorCode&) const noexcept = default;

private:
    value_type code_;
};

}  // namespace tinyos::err
