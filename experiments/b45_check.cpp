#include "storage/disk_directory.hpp"
#include "storage/disk_file.hpp"
#include "storage/superblock.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>

using namespace tinyos::storage;

namespace {
constexpr std::size_t kSectorCount = 128;
constexpr std::size_t kSectorSize = 512;
std::array<unsigned char, kSectorCount * kSectorSize> g_image{};
std::array<std::uint64_t, 16> g_writes{};
std::size_t g_write_count{};

void put_u32(std::size_t offset, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        g_image[offset + i] = static_cast<unsigned char>((value >> (8 * i)) & 0xffU);
    }
}


int read_sector(std::uint64_t sector, std::span<unsigned char> destination) noexcept {
    if (sector >= kSectorCount || destination.size() != kSectorSize) {
        return -1;
    }
    for (std::size_t i = 0; i < kSectorSize; ++i) {
        destination[i] = g_image[sector * kSectorSize + i];
    }
    return 0;
}

int write_sector(std::uint64_t sector, std::span<const unsigned char> source) noexcept {
    if (sector >= kSectorCount || source.size() != kSectorSize) {
        return -1;
    }
    if (g_write_count == g_writes.size()) {
        return -1;
    }
    g_writes[g_write_count++] = sector;
    for (std::size_t i = 0; i < kSectorSize; ++i) {
        g_image[sector * kSectorSize + i] = source[i];
    }
    return 0;
}

void build_fixture() {
    g_image.fill(0);
    put_u32(0 * kSectorSize + 0, 0x31534f54U);
    put_u32(0 * kSectorSize + 4, 1);
    put_u32(0 * kSectorSize + 8, 128);
    put_u32(0 * kSectorSize + 12, 1);
    put_u32(0 * kSectorSize + 16, 4);
    put_u32(0 * kSectorSize + 20, 1);
    put_u32(0 * kSectorSize + 24, 121);

    g_image[1 * kSectorSize + 0] = 0x01; // inode 0 used
    g_image[1 * kSectorSize + 2] = 0x06; // inode 17 and 18 used
    g_image[6 * kSectorSize + 0] = 0x03; // data sector 7 and 8 used

    put_u32(2 * kSectorSize + 0, 2);  // root kind = directory
    put_u32(2 * kSectorSize + 4, 64); // root size = 64
    put_u32(2 * kSectorSize + 8, 7);  // root data sector = 7

    put_u32(3 * kSectorSize + 32, 1);  // inode 17 kind = file
    put_u32(3 * kSectorSize + 36, 13); // size = 13
    put_u32(3 * kSectorSize + 40, 8);  // data sector = 8

    put_u32(3 * kSectorSize + 64, 1); // inode 18 kind = file
    put_u32(3 * kSectorSize + 68, 0); // size = 0
    put_u32(3 * kSectorSize + 72, 0); // data sector = 0

    const char* hello_old = "hello-old";
    for (std::size_t i = 0; hello_old[i] != '\0'; ++i) {
        g_image[7 * kSectorSize + i] = static_cast<unsigned char>(hello_old[i]);
    }
    put_u32(7 * kSectorSize + 28, 18);

    const char* hello = "hello";
    for (std::size_t i = 0; hello[i] != '\0'; ++i) {
        g_image[7 * kSectorSize + 32 + i] = static_cast<unsigned char>(hello[i]);
    }
    put_u32(7 * kSectorSize + 32 + 28, 17);

    const unsigned char payload[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
        0x7f, 0x80, 0xfe, 0xff, 0x2a, 0x0a,
    };
    for (std::size_t i = 0; i < sizeof(payload); ++i) {
        g_image[8 * kSectorSize + i] = payload[i];
    }
    for (std::size_t i = sizeof(payload); i < kSectorSize; ++i) {
        g_image[8 * kSectorSize + i] = 0xcc;
    }
}

int check(bool condition, const char* message) {
    if (!condition) {
        std::printf("[FAIL] %s\n", message);
        return 1;
    }
    return 0;
}
} // namespace

int main() {
    build_fixture();
    const auto original = g_image;

    SuperblockLayout layout{};
    const auto superblock = std::span<const unsigned char>(g_image.data(), kSectorSize);
    if (check(decode_superblock(superblock, kSectorCount, layout) == 0,
              "decode superblock")) {
        return 1;
    }

    const BlockCacheIO io{read_sector, write_sector};
    std::uint32_t inode_id = 99;
    const char new_name[] = "new";
    if (check(create_empty_root_file(io, layout,
              std::span<const char>(new_name, 3), inode_id) == 0,
              "create new")) {
        return 1;
    }
    if (check(inode_id == 1, "new inode is 1")) {
        return 1;
    }
    const std::array<std::uint64_t, 4> expected_writes{1, 2, 7, 2};
    if (check(g_write_count == expected_writes.size(),
              "four write requests") ||
        !std::equal(expected_writes.begin(), expected_writes.end(), g_writes.begin())) {
        std::printf("[FAIL] write order got %zu:", g_write_count);
        for (std::size_t i = 0; i < g_write_count; ++i) {
            std::printf(" %llu", (unsigned long long)g_writes[i]);
        }
        std::printf("\n");
        return 1;
    }

    auto expected = original;
    expected[1 * kSectorSize + 0] = 0x03;
    for (std::size_t i = 0; i < 4; ++i) {
        expected[2 * kSectorSize + 4 + i] =
            static_cast<unsigned char>((96U >> (8 * i)) & 0xffU);
    }
    expected[2 * kSectorSize + 32] = 1;
    for (std::size_t i = 33; i < 64; ++i) {
        expected[2 * kSectorSize + i] = 0;
    }
    for (std::size_t i = 0; i < 32; ++i) {
        expected[7 * kSectorSize + 64 + i] = 0;
    }
    const char* new_text = "new";
    for (std::size_t i = 0; new_text[i] != '\0'; ++i) {
        expected[7 * kSectorSize + 64 + i] = static_cast<unsigned char>(new_text[i]);
    }
    for (std::size_t i = 0; i < 4; ++i) {
        expected[7 * kSectorSize + 64 + 28 + i] =
            static_cast<unsigned char>((1U >> (8 * i)) & 0xffU);
    }
    if (check(expected == g_image, "image delta")) {
        return 1;
    }

    BlockCache lookup_cache{kSectorCount, io};
    std::uint32_t found = 99;
    if (check(lookup_root_file(lookup_cache, layout,
              std::span<const char>(new_name, 3), found) == 0 && found == 1,
              "lookup new")) {
        return 1;
    }
    std::array<unsigned char, 4> eof{0xa5, 0xa5, 0xa5, 0xa5};
    if (check(read_disk_file_at(lookup_cache, layout, 1, 0, eof) == 0 &&
              eof == std::array<unsigned char, 4>{0xa5, 0xa5, 0xa5, 0xa5},
              "new is empty")) {
        return 1;
    }

    found = 99;
    if (check(lookup_root_file(lookup_cache, layout,
              std::span<const char>("hello", 5), found) == 0 && found == 17,
              "hello still found")) {
        return 1;
    }
    std::array<unsigned char, 16> hello_data{};
    hello_data.fill(0xa5);
    if (check(read_disk_file_at(lookup_cache, layout, 17, 0, hello_data) == 13,
              "hello still 13 bytes")) {
        return 1;
    }

    std::printf("[PASS] B45 create empty root file\n");
    return 0;
}
