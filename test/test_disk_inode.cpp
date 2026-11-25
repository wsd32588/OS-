#include "storage/disk_inode.hpp"

#include <array>
#include <cstdint>
#include <source_location>
#include <span>

#include "test_support.hpp"

namespace {

using tinyos::storage::DiskInode;
using tinyos::storage::DiskInodeLocation;
using tinyos::storage::SuperblockLayout;
using tinyos::storage::decode_disk_inode;
using tinyos::storage::locate_disk_inode;
using tinyos_test::require_equal;
using tinyos_test::run_case;

using Record = std::array<unsigned char, 32>;
constexpr SuperblockLayout kLayout{128, {1, 1}, {2, 4}, {6, 1}, {7, 121}};
constexpr DiskInodeLocation kLocationSentinel{0x4601, 0x4602};
constexpr DiskInode kInodeSentinel{0x4603, 0x4604};

// Spell out the little-endian bytes independently of the decoder.
constexpr Record kRegularRecord{1, 0, 0, 0, 13, 0, 0, 0, 8, 0, 0, 0};
constexpr Record kEmptyRecord{1, 0, 0, 0};
constexpr Record kLastSectorRecord{1, 0, 0, 0, 0, 2, 0, 0, 127, 0, 0, 0};

void test_location_boundaries() {
    struct Case {
        std::uint32_t inode_id;
        DiskInodeLocation expected;
    };
    constexpr Case cases[] = {
        {0, {2, 0}},
        {15, {2, 480}},
        {16, {3, 0}},
        {17, {3, 32}},
        {63, {5, 480}},
    };

    for (const auto& [inode_id, expected] : cases) {
        DiskInodeLocation out{kLocationSentinel};
        require_equal(locate_disk_inode(kLayout, inode_id, out), 0, "inode ID is valid");
        require_equal(out.sector, expected.sector, "inode record sector");
        require_equal(out.byte_offset, expected.byte_offset, "inode record byte offset");
    }

    DiskInodeLocation out{kLocationSentinel};
    require_equal(locate_disk_inode(kLayout, 64, out), -1, "first out-of-table ID is rejected");
    require_equal(out.sector, kLocationSentinel.sector, "location failure preserves sector");
    require_equal(out.byte_offset, kLocationSentinel.byte_offset,
                  "location failure preserves byte offset");
}

void expect_decoded(const Record& record, DiskInode expected,
                    std::source_location location = std::source_location::current()) {
    DiskInode out{kInodeSentinel};
    require_equal(decode_disk_inode(record, kLayout.data, out), 0, "valid inode decodes", location);
    require_equal(out.size_bytes, expected.size_bytes, "decoded file size", location);
    require_equal(out.data_sector, expected.data_sector, "decoded data sector", location);
}

void test_valid_records() {
    expect_decoded(kRegularRecord, {13, 8});
    expect_decoded(kEmptyRecord, {0, 0});
    expect_decoded(kLastSectorRecord, {512, 127});
}

void expect_rejected(std::span<const unsigned char> record,
                     std::source_location location = std::source_location::current()) {
    DiskInode out{kInodeSentinel};
    const int result = decode_disk_inode(record, kLayout.data, out);
    require_equal(result, -1, "invalid inode is rejected", location);
    require_equal(out.size_bytes, kInodeSentinel.size_bytes, "size is unchanged", location);
    require_equal(out.data_sector, kInodeSentinel.data_sector, "sector is unchanged", location);
}

void test_invalid_records() {
    expect_rejected(std::span{kRegularRecord}.first(31));

    Record bytes{kRegularRecord};
    bytes[0] = 2;
    expect_rejected(bytes);

    bytes = kRegularRecord;
    bytes.back() = 1;
    expect_rejected(bytes);

    bytes = kLastSectorRecord;
    bytes[4] = 1; // Size 513 in little endian.
    expect_rejected(bytes);

    bytes = kEmptyRecord;
    bytes[8] = 8;
    expect_rejected(bytes);

    bytes = kRegularRecord;
    bytes[8] = 0;
    expect_rejected(bytes);
    bytes[8] = 6;
    expect_rejected(bytes);
    bytes[8] = 128;
    expect_rejected(bytes);
}

}

int test_disk_inode() {
    bool passed = true;
    passed = run_case("disk inode: record location boundaries", test_location_boundaries) && passed;
    passed = run_case("disk inode: valid little-endian records", test_valid_records) && passed;
    passed = run_case("disk inode: rejection preserves output", test_invalid_records) && passed;
    return passed ? 0 : -1;
}
