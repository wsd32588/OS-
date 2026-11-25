#include "storage/disk_directory.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <source_location>
#include <span>
#include <string_view>

#include "storage/disk_file.hpp"
#include "storage/disk_inode.hpp"
#include "test_support.hpp"

namespace {

using tinyos::storage::BlockCache;
using tinyos::storage::decode_disk_inode;
using tinyos::storage::DiskInode;
using tinyos::storage::lookup_root_file;
using tinyos::storage::read_disk_file_at;
using tinyos::storage::SuperblockLayout;
using tinyos_test::require;
using tinyos_test::require_equal;
using tinyos_test::run_case;

constexpr SuperblockLayout kLayout{128, {1, 1}, {2, 4}, {6, 1}, {7, 121}};
constexpr std::uint64_t kRootTableSector = 2;
constexpr std::uint64_t kDirectorySector = 7;
constexpr std::uint32_t kSentinelInode = 99;
constexpr std::size_t kEntrySize = 32;
constexpr std::size_t kNameFieldSize = 28;

using Sector = std::array<unsigned char, 512>;

struct MemoryDisk {
    Sector root_table{};
    Sector directory{};
    std::array<std::uint64_t, 4> reads{};
    std::size_t read_count{};
    bool fail_directory_read{};
};

// BlockCache callbacks lack a context parameter. Each test prepares this fixture.
MemoryDisk g_disk{};

int read_sector(std::uint64_t sector, std::span<unsigned char> destination) noexcept {
    if (g_disk.read_count == g_disk.reads.size()) {
        std::abort();
    }
    g_disk.reads[g_disk.read_count++] = sector;

    if (destination.size() != g_disk.root_table.size()) {
        return -1;
    }
    if (sector == kRootTableSector) {
        std::ranges::copy(g_disk.root_table, destination.begin());
        return 0;
    }
    if (sector == kDirectorySector && !g_disk.fail_directory_read) {
        std::ranges::copy(g_disk.directory, destination.begin());
        return 0;
    }
    return -1;
}

void set_entry(std::size_t slot, std::string_view name, unsigned char inode) {
    auto entry = std::span{g_disk.directory}.subspan(slot * kEntrySize, kEntrySize);
    std::ranges::fill(entry, 0);
    std::ranges::copy(name, entry.begin());
    entry[kNameFieldSize] = inode;
}

void setup_disk() {
    g_disk = {};
    g_disk.root_table[0] = 2;
    g_disk.root_table[4] = 64;
    g_disk.root_table[8] = kDirectorySector;
    set_entry(0, "hello-old", 18);
    set_entry(1, "hello", 17);
}

void require_reads(std::initializer_list<std::uint64_t> expected, std::source_location location) {
    const std::span observed{g_disk.reads.data(), g_disk.read_count};
    require(std::ranges::equal(observed, expected), "expected device reads", location);
}

void expect_lookup(
    std::string_view name,
    std::initializer_list<std::uint64_t> reads,
    std::uint32_t expected_inode = kSentinelInode,
    std::source_location location = std::source_location::current()
) {
    g_disk.read_count = 0;
    BlockCache cache{kLayout.total_sectors, {read_sector, nullptr}};
    auto inode_id = kSentinelInode;
    const auto result = lookup_root_file(cache, kLayout, {name.data(), name.size()}, inode_id);
    const int expected_result = expected_inode == kSentinelInode ? -1 : 0;
    require_equal(result, expected_result, "lookup status", location);
    require_equal(inode_id, expected_inode, "lookup inode or unchanged sentinel", location);
    require_reads(reads, location);
}

void test_lookup_names() {
    setup_disk();
    expect_lookup("hello", {kRootTableSector, kDirectorySector}, 17);
    expect_lookup("hell", {kRootTableSector, kDirectorySector});
    set_entry(0, "a.", 18);
    expect_lookup("a.", {kRootTableSector, kDirectorySector}, 18);
    expect_lookup("/hello", {});
    expect_lookup(".", {});
    expect_lookup("..", {});
}

void test_root_inode_kind_and_size() {
    setup_disk();
    g_disk.root_table[0] = 1;
    expect_lookup("hello", {kRootTableSector});
    g_disk.root_table[0] = 2;
    g_disk.root_table[4] = 33;
    expect_lookup("hello", {kRootTableSector});
    g_disk.root_table[4] = 0;
    g_disk.root_table[8] = 0;
    expect_lookup("hello", {kRootTableSector});
}

void test_bad_directory_data() {
    setup_disk();
    set_entry(1, "hello", 64);
    expect_lookup("hello", {kRootTableSector, kDirectorySector});

    setup_disk();
    const auto name_field = std::span{g_disk.directory}.first(kNameFieldSize);
    std::ranges::fill(name_field, 'x');
    expect_lookup("hello", {kRootTableSector, kDirectorySector});
    set_entry(0, "bad/name", 18);
    expect_lookup("hello", {kRootTableSector, kDirectorySector});
    set_entry(0, ".", 18);
    expect_lookup("hello", {kRootTableSector, kDirectorySector});
    set_entry(0, "..", 18);
    expect_lookup("hello", {kRootTableSector, kDirectorySector});
    set_entry(0, "hello-old", 18);
    name_field[10] = 'x'; // After the NUL terminator at byte 9.
    expect_lookup("hello", {kRootTableSector, kDirectorySector});

    setup_disk();
    g_disk.fail_directory_read = true;
    expect_lookup("hello", {kRootTableSector, kDirectorySector});
}

void test_regular_file_rejects_directory() {
    setup_disk();
    DiskInode out{42, 99};
    const auto record = std::span{g_disk.root_table}.first(32);
    require_equal(decode_disk_inode(record, kLayout.data, out), -1, "B40 rejects directory");
    require_equal(out.size_bytes, 42U, "B40 preserves size");
    require_equal(out.data_sector, 99U, "B40 preserves sector");

    BlockCache cache{kLayout.total_sectors, {read_sector, nullptr}};
    std::array<unsigned char, 4> destination{0xa5, 0xa5, 0xa5, 0xa5};
    const auto before = destination;
    require_equal(
        read_disk_file_at(cache, kLayout, 0, 0, destination),
        -1L,
        "B41 rejects directory"
    );
    require(destination == before, "B41 preserves destination");
    require_reads({kRootTableSector}, std::source_location::current());
}

} // namespace

int test_disk_directory() {
    bool passed = true;
    passed = run_case("root directory: exact lookup and input names", test_lookup_names) && passed;
    passed = run_case(
                 "root directory: root type, size and empty directory",
                 test_root_inode_kind_and_size
             ) &&
             passed;
    passed = run_case(
                 "root directory: malformed directory data and failed reads",
                 test_bad_directory_data
             ) &&
             passed;
    passed = run_case(
                 "root directory: regular file operations reject directory",
                 test_regular_file_rejects_directory
             ) &&
             passed;
    return passed ? 0 : -1;
}
