#include "storage/data_bitmap.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <source_location>
#include <span>

#include "test_support.hpp"

namespace {

using tinyos::storage::allocate_data_bit;
using tinyos::storage::allocate_inode_bit;
using tinyos::storage::free_data_bit;
using tinyos::storage::SuperblockLayout;
using tinyos_test::require_equal;
using tinyos_test::run_case;

using Bitmap = std::array<unsigned char, 512>;
constexpr std::uint32_t kDataSectors = 121;
constexpr std::uint32_t kSentinelBit = 0xffff'ffffU;
constexpr SuperblockLayout kInodeLayout{128, {1, 1}, {2, 4}, {6, 1}, {7, 121}};

void expect_allocation(Bitmap& bitmap, std::uint32_t expected_bit) {
    std::uint32_t out_bit = kSentinelBit;
    require_equal(allocate_data_bit(bitmap, kDataSectors, out_bit), 0,
                  "allocation must succeed");
    require_equal(out_bit, expected_bit, "allocator must return the lowest available bit");
}

void test_cross_byte_allocate_and_free() {
    Bitmap bitmap{};
    bitmap.fill(0x5a);
    bitmap[0] = 0x7f;
    bitmap[1] = 0x00;
    Bitmap expected = bitmap;

    expect_allocation(bitmap, 7);
    expected[0] = 0xff;
    require_equal(bitmap, expected, "allocating bit 7 changes only the high bit of byte 0");

    expect_allocation(bitmap, 8);
    expected[1] = 0x01;
    require_equal(bitmap, expected, "allocating bit 8 changes only the low bit of byte 1");

    require_equal(free_data_bit(bitmap, kDataSectors, 7), 0, "freeing bit 7 must succeed");
    expected[0] = 0x7f;
    require_equal(bitmap, expected, "freeing bit 7 preserves neighboring bits and bytes");

    require_equal(free_data_bit(bitmap, kDataSectors, 7), -1, "double free must reject");
    require_equal(bitmap, expected, "double free preserves the bitmap");

    expect_allocation(bitmap, 7);
    expected[0] = 0xff;
    require_equal(bitmap, expected, "the next allocation reuses only bit 7");
}

void test_last_data_bit_and_padding() {
    Bitmap bitmap{};
    std::fill_n(bitmap.begin(), 15, 0xff);
    Bitmap expected = bitmap;

    expect_allocation(bitmap, 120);
    expected[15] = 0x01;
    require_equal(bitmap, expected, "the last effective bit is bit 120");

    std::uint32_t out_bit = kSentinelBit;
    require_equal(allocate_data_bit(bitmap, kDataSectors, out_bit), -1,
                  "zeroes in padding cannot satisfy an allocation");
    require_equal(out_bit, kSentinelBit, "a full bitmap preserves the output bit index");
    require_equal(bitmap, expected, "a full bitmap preserves padding and allocated bits");

    // Set bit 121 so a missing range check cannot reject it merely because it is clear.
    bitmap[15] = 0x03;
    expected[15] = 0x03;
    require_equal(free_data_bit(bitmap, kDataSectors, 121), -1, "padding cannot be freed");
    require_equal(bitmap, expected, "rejecting a free of padding preserves the entire bitmap");
}

void expect_invalid_input(Bitmap& bitmap, std::span<unsigned char> input,
                          std::uint32_t data_sector_count) {
    const Bitmap before = bitmap;
    std::uint32_t out_bit = kSentinelBit;
    require_equal(allocate_data_bit(input, data_sector_count, out_bit), -1,
                  "allocation must reject invalid input");
    require_equal(out_bit, kSentinelBit, "invalid allocation preserves the output bit index");
    require_equal(bitmap, before, "invalid allocation preserves the entire bitmap");

    require_equal(free_data_bit(input, data_sector_count, 1), -1,
                  "free must reject invalid input");
    require_equal(bitmap, before, "invalid free preserves the entire bitmap");
}

void test_invalid_inputs_preserve_state() {
    Bitmap bitmap{};
    bitmap.fill(0x5a);
    // A free bit 0 and occupied bit 1 make either missed validation observable.
    bitmap[0] = 0x02;
    expect_invalid_input(bitmap, std::span{bitmap}.first(511), kDataSectors);
    expect_invalid_input(bitmap, bitmap, 0);
    expect_invalid_input(bitmap, bitmap, 4097);
}

void test_inode_allocates_lowest_free_id() {
    Bitmap bitmap{};
    bitmap[0] = 0x01;
    bitmap[2] = 0x06;
    Bitmap expected = bitmap;

    std::uint32_t inode_id = kSentinelBit;
    require_equal(allocate_inode_bit(bitmap, kInodeLayout, inode_id), 0,
                  "the first inode allocation succeeds");
    require_equal(inode_id, 1U, "the root inode is already occupied");
    expected[0] = 0x03;
    require_equal(bitmap, expected, "the first allocation changes only bit 1");

    require_equal(allocate_inode_bit(bitmap, kInodeLayout, inode_id), 0,
                  "the second inode allocation succeeds");
    require_equal(inode_id, 2U, "the second allocation skips the occupied inodes");
    expected[0] = 0x07;
    require_equal(bitmap, expected, "the second allocation changes only bit 2");
}

void expect_rejected_inode_allocation(
    const Bitmap& bitmap,
    std::span<unsigned char> input,
    const SuperblockLayout& layout,
    std::source_location location = std::source_location::current()
) {
    const Bitmap before = bitmap;
    std::uint32_t inode_id = kSentinelBit;
    require_equal(allocate_inode_bit(input, layout, inode_id), -1,
                  "inode allocation must reject", location);
    require_equal(inode_id, kSentinelBit, "rejection preserves the inode output", location);
    require_equal(bitmap, before, "rejection preserves the entire inode bitmap", location);
}

void test_inode_table_capacity_limits_scan() {
    Bitmap bitmap{};
    // Four table sectors contain 64 records, even though the bitmap has zero padding.
    std::fill_n(bitmap.begin(), 8, 0xff);
    expect_rejected_inode_allocation(bitmap, bitmap, kInodeLayout);
}

void test_invalid_inode_geometry_preserves_state() {
    Bitmap bitmap{};
    bitmap[0] = 0x01;
    expect_rejected_inode_allocation(bitmap, std::span{bitmap}.first(511), kInodeLayout);

    auto layout = kInodeLayout;
    layout.inode_bitmap.sector_count = 2;
    expect_rejected_inode_allocation(bitmap, bitmap, layout);

    layout = kInodeLayout;
    layout.inode_table.sector_count = 257;
    expect_rejected_inode_allocation(bitmap, bitmap, layout);

    layout.inode_table.sector_count = 0;
    expect_rejected_inode_allocation(bitmap, bitmap, layout);

    bitmap[0] = 0x02;
    expect_rejected_inode_allocation(bitmap, bitmap, kInodeLayout);
}

}

int test_data_bitmap() {
    bool passed = true;
    passed = run_case("data bitmap: allocate and free across bytes",
                      test_cross_byte_allocate_and_free) && passed;
    passed = run_case("data bitmap: last effective bit and padding",
                      test_last_data_bit_and_padding) && passed;
    passed = run_case("data bitmap: invalid inputs preserve state",
                      test_invalid_inputs_preserve_state) && passed;
    passed = run_case("inode bitmap: successive lowest free IDs",
                      test_inode_allocates_lowest_free_id) && passed;
    passed = run_case("inode bitmap: table capacity excludes zero padding",
                      test_inode_table_capacity_limits_scan) && passed;
    passed = run_case("inode bitmap: invalid geometry or root bit preserves state",
                      test_invalid_inode_geometry_preserves_state) && passed;
    return passed ? 0 : -1;
}
