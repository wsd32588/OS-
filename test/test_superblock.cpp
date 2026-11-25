#include "storage/superblock.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include "test_support.hpp"

namespace {

using tinyos::storage::SectorRange;
using tinyos::storage::SuperblockLayout;
using tinyos::storage::decode_superblock;
using tinyos_test::require_equal;
using tinyos_test::run_case;

using Sector = std::array<unsigned char, 512>;
constexpr std::uint64_t kDeviceSectors = 128;
constexpr std::size_t kVersionOffset = 4;
constexpr std::size_t kFirstCountOffset = 12;
constexpr std::size_t kDataCountOffset = 24;

// Spell out the on-disk bytes independently of the production decoder.
constexpr Sector kValidSector{
    0x54, 0x4f, 0x53, 0x31,
    1, 0, 0, 0,
    128, 0, 0, 0,
    1, 0, 0, 0,
    4, 0, 0, 0,
    1, 0, 0, 0,
    121, 0, 0, 0,
};

constexpr SuperblockLayout kExpected{128, {1, 1}, {2, 4}, {6, 1}, {7, 121}};
constexpr SuperblockLayout kSentinel{0x4601, {0x4602, 0x4603}, {0x4604, 0x4605},
                                      {0x4606, 0x4607}, {0x4608, 0x4609}};

std::array<std::uint32_t, 2> range_values(SectorRange range) {
    return {range.start_sector, range.sector_count};
}

void expect_layout(const SuperblockLayout& actual, const SuperblockLayout& expected) {
    require_equal(actual.total_sectors, expected.total_sectors, "total sector count");
    require_equal(range_values(actual.inode_bitmap), range_values(expected.inode_bitmap),
                  "inode bitmap start and length");
    require_equal(range_values(actual.inode_table), range_values(expected.inode_table),
                  "inode table start and length");
    require_equal(range_values(actual.data_bitmap), range_values(expected.data_bitmap),
                  "data bitmap start and length");
    require_equal(range_values(actual.data), range_values(expected.data), "data start and length");
}

void expect_rejected(std::span<const unsigned char> bytes,
                     std::uint64_t device_sectors = kDeviceSectors) {
    SuperblockLayout out = kSentinel;
    require_equal(decode_superblock(bytes, device_sectors, out), -1,
                  "invalid superblock is rejected");
    expect_layout(out, kSentinel);
}

void test_valid_sector() {
    SuperblockLayout out = kSentinel;
    require_equal(decode_superblock(kValidSector, kDeviceSectors, out), 0,
                  "valid superblock decodes");
    expect_layout(out, kExpected);
}

void test_short_input() {
    expect_rejected(std::span{kValidSector}.first(511));
}

void test_bad_magic() {
    Sector bytes = kValidSector;
    bytes[0] ^= 1;
    expect_rejected(bytes);
}

void test_unknown_version() {
    Sector bytes = kValidSector;
    bytes[kVersionOffset] = 2;
    expect_rejected(bytes);
}

void test_nonzero_reserved_byte() {
    Sector bytes = kValidSector;
    bytes.back() = 1;
    expect_rejected(bytes);
}

void test_capacity_mismatch() {
    expect_rejected(kValidSector, kDeviceSectors - 1);
    expect_rejected(kValidSector, (std::uint64_t{1} << 32) + kDeviceSectors);
}

void test_zero_region_length() {
    for (std::size_t offset = kFirstCountOffset; offset <= kDataCountOffset; offset += 4) {
        Sector bytes = kValidSector;
        const std::size_t receiver = offset == kDataCountOffset ? kFirstCountOffset : kDataCountOffset;
        // Keep the total valid so an independent nonzero check is needed.
        bytes[receiver] += bytes[offset];
        bytes[offset] = 0;
        expect_rejected(bytes);
    }
}

void test_sum_mismatch() {
    Sector bytes = kValidSector;
    --bytes[kDataCountOffset];
    expect_rejected(bytes);
}

void test_sum_would_wrap_in_32_bits() {
    // 1 + UINT32_MAX + 1 + 1 + 126 is (1 << 32) + 128, not 128.
    static_assert(std::uint64_t{1} + std::numeric_limits<std::uint32_t>::max() + 1 + 1 + 126 ==
                  (std::uint64_t{1} << 32) + kDeviceSectors);
    Sector bytes = kValidSector;
    bytes[kFirstCountOffset] = 0xff;
    bytes[kFirstCountOffset + 1] = 0xff;
    bytes[kFirstCountOffset + 2] = 0xff;
    bytes[kFirstCountOffset + 3] = 0xff;
    bytes[kFirstCountOffset + 4] = 1;
    bytes[kDataCountOffset] = 126;
    expect_rejected(bytes);
}

}

int test_superblock() {
    bool passed = true;
    passed = run_case("superblock: valid little-endian ranges", test_valid_sector) && passed;
    passed = run_case("superblock: short input", test_short_input) && passed;
    passed = run_case("superblock: bad magic", test_bad_magic) && passed;
    passed = run_case("superblock: unknown version", test_unknown_version) && passed;
    passed = run_case("superblock: reserved byte", test_nonzero_reserved_byte) && passed;
    passed = run_case("superblock: device capacity mismatch", test_capacity_mismatch) && passed;
    passed = run_case("superblock: zero-length region", test_zero_region_length) && passed;
    passed = run_case("superblock: total sum mismatch", test_sum_mismatch) && passed;
    passed = run_case("superblock: 32-bit wraparound trap", test_sum_would_wrap_in_32_bits) && passed;
    return passed ? 0 : -1;
}
