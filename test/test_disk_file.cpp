#include "storage/disk_file.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <span>

#include "storage/disk_inode.hpp"
#include "test_support.hpp"

namespace {

using tinyos::storage::BlockCache;
using tinyos::storage::BlockCacheIO;
using tinyos::storage::decode_disk_inode;
using tinyos::storage::DiskInode;
using tinyos::storage::initialize_empty_file_inode;
using tinyos::storage::kDiskInodeRecordSize;
using tinyos::storage::read_disk_file_at;
using tinyos::storage::SuperblockLayout;
using tinyos_test::require;
using tinyos_test::require_equal;
using tinyos_test::run_case;

constexpr SuperblockLayout kLayout{128, {1, 1}, {2, 4}, {6, 1}, {7, 121}};
constexpr std::uint64_t kTableSector = 3;
constexpr std::uint64_t kDataSector = 8;
constexpr std::uint32_t kEmptyInodeId = 16;
constexpr std::uint32_t kRegularInodeId = 17;
constexpr std::uint32_t kInitializedEmptyInodeId = 18;
constexpr std::uint32_t kReservedInodeId = 19;
constexpr std::size_t kRegularRecordOffset = 32;
constexpr std::size_t kInitializedEmptyRecordOffset = 64;
constexpr std::size_t kReservedRecordOffset = 96;
constexpr unsigned char kSentinel = 0xa5;

using Sector = std::array<unsigned char, 512>;
constexpr std::array<unsigned char, kDiskInodeRecordSize>
    kRegularRecord{1, 0, 0, 0, 13, 0, 0, 0, 8};
constexpr std::array<unsigned char, 13> kPayload{
    0x00,
    0x01,
    0x02,
    0x03,
    0x04,
    0x05,
    0x06,
    0x7f,
    0x80,
    0xfe,
    0xff,
    0x2a,
    0x0a,
};

struct IoCall {
    std::uint64_t sector;
    bool write;

    bool operator==(const IoCall&) const = default;
};

constexpr IoCall kReadTable{kTableSector, false};
constexpr IoCall kWriteTable{kTableSector, true};

struct MemoryDisk {
    Sector inode_table{};
    Sector data{};
    std::array<IoCall, 4> calls{};
    std::size_t call_count{};
    bool fail_data_read{};
    bool fail_table_write{};
};

// BlockCache callbacks lack a context parameter. Each request resets this fixture.
MemoryDisk g_disk{};

void record_call(IoCall call) noexcept {
    if (g_disk.call_count == g_disk.calls.size()) {
        std::abort();
    }
    g_disk.calls[g_disk.call_count++] = call;
}

int read_sector(std::uint64_t sector, std::span<unsigned char> destination) noexcept {
    record_call({sector, false});

    if (destination.size() != g_disk.data.size()) {
        return -1;
    }
    if (sector == kTableSector) {
        std::ranges::copy(g_disk.inode_table, destination.begin());
        return 0;
    }
    if (sector == kDataSector && !g_disk.fail_data_read) {
        std::ranges::copy(g_disk.data, destination.begin());
        return 0;
    }
    return -1;
}

int write_sector(std::uint64_t sector, std::span<const unsigned char> source) noexcept {
    record_call({sector, true});
    if (sector != kTableSector || source.size() != g_disk.inode_table.size() ||
        g_disk.fail_table_write) {
        return -1;
    }
    std::ranges::copy(source, g_disk.inode_table.begin());
    return 0;
}

std::span<const IoCall> io_trace() {
    return {g_disk.calls.data(), g_disk.call_count};
}

enum class Fault { None, InvalidDataSector, DataReadFailure };

struct ReadCase {
    std::uint32_t inode_id;
    std::size_t offset;
    std::size_t destination_size;
    long result;
    std::span<const unsigned char> bytes;
    std::initializer_list<std::uint64_t> reads;
    Fault fault{Fault::None};
};

void expect_read(
    const ReadCase& scenario,
    std::source_location location = std::source_location::current()
) {
    g_disk = {};
    g_disk.inode_table[0] = 1; // inode 16 is a regular file with zero size and data sector.
    const auto record = g_disk.inode_table.begin() + kRegularRecordOffset;
    std::ranges::copy(kRegularRecord, record);
    if (scenario.fault == Fault::InvalidDataSector) {
        record[8] = 128;
    }
    g_disk.fail_data_read = scenario.fault == Fault::DataReadFailure;
    g_disk.data.fill(0xcc);
    std::ranges::copy(kPayload, g_disk.data.begin());

    BlockCache cache{kLayout.total_sectors, {read_sector, nullptr}};
    std::array<unsigned char, 16> destination{};
    destination.fill(kSentinel);
    auto expected = destination;
    std::ranges::copy(scenario.bytes, expected.begin());

    const auto result = read_disk_file_at(
        cache,
        kLayout,
        scenario.inode_id,
        scenario.offset,
        std::span{destination}.first(scenario.destination_size)
    );
    require_equal(
        result,
        scenario.result,
        "file read returns the expected count or error",
        location
    );
    require(
        destination == expected,
        "file read preserves bytes outside the result prefix",
        location
    );
    const auto observed = io_trace();
    require(
        std::ranges::none_of(observed, &IoCall::write) &&
            std::ranges::equal(observed, scenario.reads, {}, &IoCall::sector),
        "expected device read sequence",
        location
    );
}

void test_content_and_tail() {
    const std::span bytes{kPayload};
    expect_read({kRegularInodeId, 0, 16, 13, bytes, {kTableSector, kDataSector}});
    expect_read({kRegularInodeId, 8, 4, 4, bytes.subspan(8, 4), {kTableSector, kDataSector}});
    expect_read({kRegularInodeId, 10, 8, 3, bytes.subspan(10), {kTableSector, kDataSector}});
}

void test_no_data_read() {
    expect_read({kRegularInodeId, 13, 8, 0, {}, {kTableSector}});
    expect_read(
        {kRegularInodeId, std::numeric_limits<std::size_t>::max(), 8, 0, {}, {kTableSector}}
    );
    expect_read({kRegularInodeId, 0, 0, 0, {}, {kTableSector}});
    expect_read({kEmptyInodeId, 0, 8, 0, {}, {kTableSector}});
}

void test_failed_reads() {
    expect_read({64, 0, 8, -1, {}, {}});
    expect_read({kRegularInodeId, 0, 8, -1, {}, {kTableSector}, Fault::InvalidDataSector});
    expect_read(
        {kRegularInodeId, 0, 8, -1, {}, {kTableSector, kDataSector}, Fault::DataReadFailure}
    );
}

void prepare_inode_table() {
    g_disk = {};
    std::ranges::copy(kRegularRecord, g_disk.inode_table.begin() + kRegularRecordOffset);
    g_disk.inode_table[kInitializedEmptyRecordOffset] = 1;
    g_disk.inode_table.back() = kSentinel;
}

void test_initialize_inode() {
    prepare_inode_table();
    auto expected = g_disk.inode_table;
    expected[kReservedRecordOffset] = 1;
    require_equal(
        initialize_empty_file_inode({read_sector, write_sector}, kLayout, kReservedInodeId),
        0,
        "initialize empty file inode"
    );
    require(
        std::ranges::equal(io_trace(), std::array{kReadTable, kWriteTable}),
        "read then write table"
    );
    require(g_disk.inode_table == expected, "only the reserved inode's kind byte changes");

    DiskInode decoded{77, 88};
    const auto record =
        std::span{g_disk.inode_table}.subspan(kReservedRecordOffset, kDiskInodeRecordSize);
    require_equal(decode_disk_inode(record, kLayout.data, decoded), 0, "decode initialized inode");
    require_equal(decoded.size_bytes, 0U, "empty file size remains zero");
    require_equal(decoded.data_sector, 0U, "empty file holds no data sector");
}

void expect_rejected_initialization(
    BlockCacheIO io,
    std::uint32_t inode_id,
    std::initializer_list<IoCall> calls,
    std::source_location location = std::source_location::current()
) {
    prepare_inode_table();
    const auto before = g_disk.inode_table;
    require_equal(
        initialize_empty_file_inode(io, kLayout, inode_id),
        -1,
        "reject initialization",
        location
    );
    require(std::ranges::equal(io_trace(), calls), "expected I/O sequence", location);
    require(g_disk.inode_table == before, "keep inode table unchanged", location);
}

void test_rejected_initializations() {
    const BlockCacheIO io{read_sector, write_sector};
    expect_rejected_initialization(io, 0, {});
    expect_rejected_initialization(io, 64, {});
    expect_rejected_initialization({nullptr, write_sector}, kReservedInodeId, {});
    expect_rejected_initialization({read_sector, nullptr}, kReservedInodeId, {});
    expect_rejected_initialization(io, kRegularInodeId, {kReadTable});
    expect_rejected_initialization(io, kInitializedEmptyInodeId, {kReadTable});
}

void test_inode_writeback_failure() {
    prepare_inode_table();
    g_disk.fail_table_write = true;
    const auto before = g_disk.inode_table;
    require_equal(
        initialize_empty_file_inode({read_sector, write_sector}, kLayout, kReservedInodeId),
        -1,
        "propagate inode write-back failure"
    );
    require(
        std::ranges::equal(io_trace(), std::array{kReadTable, kWriteTable}),
        "one write attempt"
    );
    require(g_disk.inode_table == before, "fake device rejected before changing disk");
}

} // namespace

int test_disk_file() {
    bool passed = true;
    passed =
        run_case("disk file: content, offset and unchanged tail", test_content_and_tail) && passed;
    passed =
        run_case("disk file: EOF and empty reads skip data sector", test_no_data_read) && passed;
    passed = run_case("disk file: failed reads preserve destination", test_failed_reads) && passed;
    passed =
        run_case("disk file: initialize reserved empty inode", test_initialize_inode) && passed;
    passed = run_case(
                 "disk file: reject invalid and occupied inode slots",
                 test_rejected_initializations
             ) &&
             passed;
    passed =
        run_case("disk file: propagate inode write-back failure", test_inode_writeback_failure) &&
        passed;
    return passed ? 0 : -1;
}
