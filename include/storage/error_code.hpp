#pragma once

#include "err/error_code.hpp"

namespace tinyos::storage {

struct StorageErrorTag;
using StorageErrorCode = err::ErrorCode<StorageErrorTag>;

namespace storage_error {

inline constexpr StorageErrorCode kOutOfInodes{-2};
inline constexpr StorageErrorCode kIoError{-3};
inline constexpr StorageErrorCode kCorruptMetadata{-4};
inline constexpr StorageErrorCode kNotFound{-5};
inline constexpr StorageErrorCode kAlreadyExists{-6};
inline constexpr StorageErrorCode kDirectoryFull{-7};
inline constexpr StorageErrorCode kInvalidArgument{-8};
inline constexpr StorageErrorCode kOutOfDataSectors{-9};
inline constexpr StorageErrorCode kFileNotEmpty{-10};
}  // namespace storage_error
}  // namespace tinyos::storage
