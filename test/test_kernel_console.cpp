#include "debug/console.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>

#include "debug/file_view.hpp"
#include "fs/builtin_fs.hpp"
#include "lib/kcstring.hpp"
#include "lib/kmemory.hpp"
#include "lib/kstring.hpp"
#include "lib/kstring_view.hpp"
#include "mm/heap.hpp"
#include "mm/heap/buddyarea.hpp"
#include "services/files.hpp"
#include "user_memory_fixture.hpp"

namespace {
using namespace tinyos_test;
using tinyos::KStringView;
using tinyos::debug::ConsoleOutput;
using tinyos::debug::KernelConsole;
using tinyos::debug::cat_file;
using tinyos::debug::hex_file;
using tinyos::fs::BuiltinFile;

constexpr char kRawCat[] = {'c', 'a', 't'};
constexpr KStringView kCatView{kRawCat, sizeof(kRawCat)};
static_assert(kCatView.data() == kRawCat && kCatView.size() == 3);
static_assert(kCatView == KStringView::from_c_string("cat"));
static_assert(kCatView != KStringView::from_c_string("cats"));
static_assert(kCatView != KStringView::from_c_string("cut"));
static_assert(KStringView{} == KStringView::from_c_string(""));
static_assert(tinyos::kcstrlen("cat") == 3 && tinyos::kcstrlen(nullptr) == 0);
static_assert([] {
    char destination[] = {'?', '?', '?', '?', '!'};
    tinyos::kcstrcpy("cat", destination);
    return KStringView{destination, 3} == kCatView &&
           destination[3] == '\0' && destination[4] == '!';
}());

constexpr std::string_view kPrompt = "kdbg> ";
constexpr std::string_view kHelp = "help\ncat PATH\nhex PATH (first 64 bytes)\n";
constexpr std::string_view kAbout = "TinyOS builtin fs\n";
constexpr std::string_view kAboutHex =
    "00000000: 54 69 6e 79 4f 53 20 62 75 69 6c 74 69 6e 20 66\n"
    "00000010: 73 0a\n";

struct Capture {
    std::array<char, 8192> bytes{};
    std::array<size_t, 1024> chunks{};
    size_t length{};
    size_t chunk_count{};
    bool overflow{};

    // Copy synchronously; assertions remain outside the noexcept callback.
    static void write(void* context, std::span<const char> source) noexcept {
        auto& capture = *static_cast<Capture*>(context);
        if (capture.chunk_count >= capture.chunks.size() ||
            source.size() > capture.bytes.size() - capture.length) {
            capture.overflow = true;
            return;
        }
        capture.chunks[capture.chunk_count++] = source.size();
        for (char byte : source) {
            capture.bytes[capture.length++] = byte;
        }
    }

    ConsoleOutput output() { return {this, write}; }
    std::string text() const {
        require(!overflow, "console capture capacity covers the complete synchronous output");
        return {bytes.data(), length};
    }
};

const BuiltinFile& lookup(std::string_view path) {
    const auto* file = tinyos::fs::lookup_file({path.data(), path.size()});
    require(file != nullptr, "use the permanent provider configured by earlier syscall tests");
    return *file;
}

void feed(KernelConsole& console, std::string_view bytes) {
    for (unsigned char byte : bytes) {
        console.feed(byte);
    }
}

void test_buddy_arena() {
    alignas(PAGE_SIZE) std::array<std::byte, PAGE_SIZE> page{};
    tinyos::mm::BuddyArena arena;
    require(arena.allocate(16) == nullptr, "arena requires a page before allocating");
    require(arena.attach_region(page.data(), page.size()), "register one aligned page");
    require(arena.allocate(0) == nullptr, "zero-size request is rejected");
    require(arena.allocate(std::numeric_limits<std::size_t>::max()) == nullptr,
            "oversized request is rejected before rounding");
    arena.release(nullptr);

    auto* small = static_cast<std::byte*>(arena.allocate(37));
    auto* second = static_cast<std::byte*>(arena.allocate(16));
    require(small == page.data() && second == page.data() + 64,
            "round 37 bytes to 64 and return aligned, disjoint blocks");
    std::fill_n(small, 37, std::byte{0xA5});
    std::fill_n(second, 16, std::byte{0x5A});
    arena.release(small);
    require(std::all_of(second, second + 16, [](std::byte value) {
        return value == std::byte{0x5A};
    }), "freeing the first block preserves the neighboring allocation");
    arena.release(second);

    auto* left = static_cast<std::byte*>(arena.allocate(PAGE_SIZE / 2));
    auto* right = static_cast<std::byte*>(arena.allocate(PAGE_SIZE / 2));
    require(left == page.data() && right == page.data() + PAGE_SIZE / 2,
            "split one page into two half-page allocations");
    arena.release(left);
    arena.release(right + 16);
    require(arena.allocate(PAGE_SIZE) == nullptr,
            "an interior pointer cannot free the remaining live half");
    arena.release(right);
    require(arena.allocate(PAGE_SIZE) == page.data(), "merge both halves back into the full page");
    arena.release(page.data());
}

void test_heap_object_helpers() {
    using tinyos::mm::kdelete;
    using tinyos::mm::kfree;
    using tinyos::mm::kmalloc;
    using tinyos::mm::knew;

    struct alignas(64) HeapObject {
        int& destructions;
        int value;

        HeapObject(int& constructions, int& destructions, int&& value) noexcept
            : destructions(destructions), value(value) {
            ++constructions;
        }
        ~HeapObject() noexcept { ++destructions; }
    };

    auto* byte = kmalloc<char>();
    require(byte != nullptr, "typed allocation defaults to sizeof(T)");
    *byte = 'a';
    auto* raw = kmalloc<HeapObject>(1);
    require(raw != nullptr && reinterpret_cast<std::uintptr_t>(raw) % alignof(HeapObject) == 0,
            "typed byte allocation preserves object alignment even for a smaller request");
    kfree(raw);

    int constructions = 0;
    int destructions = 0;
    auto* object = knew<HeapObject>(constructions, destructions, 37);
    require(object != nullptr && object->value == 37 && *byte == 'a',
            "construct with forwarded arguments without overwriting the live byte");
    require_equal(constructions, 1, "knew calls the constructor once");
    kdelete(object);
    require_equal(destructions, 1, "kdelete calls the destructor once");
    kfree(byte);

    void* page = kmalloc(PAGE_SIZE);
    require(page != nullptr, "kdelete returned storage and the page can be reused");
    require(knew<HeapObject>(constructions, destructions, 42) == nullptr,
            "knew returns null when the heap is full");
    kdelete<HeapObject>(nullptr);
    require(constructions == 1 && destructions == 1,
            "exhaustion and null deletion leave lifecycle counters unchanged");
    kfree(page);
}

void test_kstring_construction_and_replacement() {
    using tinyos::KString;
    using tinyos::mm::kfree;
    using tinyos::mm::kmalloc;

    {
        char input[] = {'c', 'a', 't'};
        KString literal{"cat"};
        KString saved{input, sizeof(input)};
        input[0] = 'b';
        require(literal.valid() && saved.valid() && saved.view() == literal.view(),
                "both direct constructors own a copy of the original text");
        require(saved.size() == 3 && saved.c_str()[3] == '\0',
                "a bounded string also exposes a null-terminated copy");

        require(saved.assign(saved.view()), "assign accepts a view of the current buffer");
        const char* before = saved.c_str();
        const std::array<char, PAGE_SIZE - 1> full_page_request{};
        require(!saved.assign({full_page_request.data(), full_page_request.size()}),
                "a second allocation cannot take the full page while old strings live");
        require(saved.valid() && saved.c_str() == before && saved.view() == kCatView,
                "failed assignment preserves the old string and buffer address");
        const char binary[] = {'a', '\0', 'b'};
        require(saved.assign({binary, sizeof(binary)}) && saved.size() == sizeof(binary) &&
                    saved.view().data()[2] == 'b' && saved.c_str()[3] == '\0',
                "a bounded assignment copies bytes after an embedded zero");
        require(saved.assign("") && saved.valid() && saved.size() == 0 && saved.c_str()[0] == '\0',
                "assigning an empty string clears the object");
    }

    void* whole_page = kmalloc(PAGE_SIZE);
    require(whole_page != nullptr, "scope exit returns the string allocations");
    KString failed{"cat"};
    KString empty{""};
    require(!failed.valid() && failed.size() == 0 && failed.c_str()[0] == '\0',
            "direct construction exposes allocation failure");
    require(empty.valid() && empty.size() == 0, "an empty string needs no heap storage");
    kfree(whole_page);
    require(failed.assign("cat") && failed.valid() && failed.view() == kCatView,
            "a failed construction can be recovered by a successful assignment");
}

void test_kernel_memory_helpers() {
    char source[] = "abcdef";
    char destination[sizeof(source)]{};
    char* copied = tinyos::kmemcpy(destination, source, sizeof(source));
    require(copied == destination && std::string_view{copied} == "abcdef",
            "byte copy preserves the destination pointer type and contents");
    tinyos::kmemmove(destination + 1, destination, 5);
    require(std::string_view{destination} == "aabcde", "right overlap copies from the end");
    tinyos::kmemmove(destination, destination + 1, 5);
    require(std::string_view{destination} == "abcdee", "left overlap copies from the beginning");
    unsigned char fill[3]{};
    unsigned char* filled = tinyos::kmemset(fill, 0x15a, 2);
    require(filled == fill && fill[0] == 0x5a && fill[1] == 0x5a && fill[2] == 0,
            "byte fill repeats the low byte and stops at the requested boundary");
    require(tinyos::kmemmove(nullptr, nullptr, 0) == nullptr,
            "an empty move accepts null ranges");
}

void test_heap_reallocation() {
    using tinyos::mm::kfree;
    using tinyos::mm::kmalloc;
    using tinyos::mm::krealloc;

    auto* first = krealloc<unsigned char>(nullptr, 17);
    require(first != nullptr, "reallocate a null pointer to obtain raw storage");
    tinyos::kmemset(first, 0x5a, 17);
    require(krealloc(first, PAGE_SIZE) == first, "grow at the same address into free buddies");
    require(krealloc(first, 24) == first, "shrink by releasing the empty right halves");

    void* blocker = kmalloc(32);
    require(blocker == first + 32, "the next allocation reuses space from the shrink");
    auto* moved = krealloc(first, 80);
    require(moved != nullptr && moved != first && moved[0] == 0x5a && moved[16] == 0x5a,
            "a busy buddy forces a move that preserves the old prefix");
    require(krealloc(moved, PAGE_SIZE) == nullptr && moved[16] == 0x5a,
            "exhaustion preserves the valid old allocation and its bytes");
    require(krealloc(moved + 1, 16) == nullptr, "only allocation start addresses can be resized");
    require(krealloc(moved, 0) == nullptr, "zero size releases the block");
    kfree(blocker);

    void* page = kmalloc(PAGE_SIZE);
    require(page != nullptr, "all blocks coalesce after releasing resized allocations");
    kfree(page);
}

void test_cat_binary_chunks_and_empty_file() {
    std::array<unsigned char, 65> source{};
    for (size_t i = 0; i < source.size(); ++i) {
        source[i] = static_cast<unsigned char>(i + 1);
    }
    source[0] = 0;
    source[1] = 0xff;
    const auto original = source;
    constexpr char path[] = "/binary";
    const BuiltinFile file{{path, sizeof(path) - 1}, source};
    const auto descriptor = file;
    Capture capture;
    require_equal(cat_file(file, capture.output()), 0, "cat succeeds for a 65-byte binary file");
    require_equal(capture.text(), std::string(reinterpret_cast<const char*>(source.data()), source.size()),
                  "cat synchronously copies every byte including NUL and ff without adding a newline");
    require(capture.chunk_count == 2 && capture.chunks[0] == 64 && capture.chunks[1] == 1,
            "cat emits actual read counts as 64 plus 1 bytes");
    require(source == original && file.path.data() == descriptor.path.data() &&
            file.path.size() == descriptor.path.size() && file.bytes.data() == descriptor.bytes.data() &&
            file.bytes.size() == descriptor.bytes.size(), "cat preserves source storage and descriptor");
    void* whole_page = tinyos::mm::kmalloc(PAGE_SIZE);
    require(whole_page != nullptr, "cat released its work buffer after EOF");
    Capture exhausted;
    const int exhausted_result = cat_file(file, exhausted.output());
    tinyos::mm::kfree(whole_page);
    require_equal(exhausted_result, -1, "cat reports heap exhaustion");
    require(exhausted.chunk_count == 0, "failed allocation produces no file output");
    Capture empty;
    require_equal(cat_file(lookup("/empty"), empty.output()), 0, "empty cat is successful");
    require_equal(hex_file(lookup("/empty"), empty.output()), 0, "empty hex is successful");
    require(empty.text().empty() && empty.chunk_count == 0, "empty files produce no data callbacks");
}

void test_hex_short_tail_and_preview_limit() {
    Capture about;
    require_equal(hex_file(lookup("/etc/about"), about.output()), 0, "hex reads the registered about file");
    require_equal(about.text(), std::string(kAboutHex), "hex has exact offsets, spacing, short tail and LF");
    require(about.chunk_count == 2 && about.chunks[0] == 58 && about.chunks[1] == 16,
            "hex emits a complete sixteen-byte row and a two-byte row");
    std::array<unsigned char, 65> source{};
    source.fill('A');
    source[0] = 0;
    source[1] = 0xff;
    source[64] = 'Z';
    const auto original = source;
    constexpr char path[] = "/binary";
    const BuiltinFile file{{path, sizeof(path) - 1}, source};
    Capture preview;
    require_equal(hex_file(file, preview.output()), 0, "hex accepts a file longer than its preview");
    const std::string expected =
        "00000000: 00 ff 41 41 41 41 41 41 41 41 41 41 41 41 41 41\n"
        "00000010: 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41\n"
        "00000020: 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41\n"
        "00000030: 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41\n";
    require_equal(preview.text(), expected, "hex prints exactly the first 64 bytes and omits byte 65");
    require(preview.chunk_count == 4 && source == original,
            "four-row preview preserves all source bytes");
}

void test_commands_and_argument_errors() {
    Capture capture;
    KernelConsole console{capture.output()};
    console.start();
    std::string expected(kPrompt);
    const auto command = [&](std::string_view input, std::string_view output) {
        feed(console, input);
        console.feed('\n');
        expected += input;
        expected += '\n';
        expected += output;
        expected += kPrompt;
    };
    command("help", kHelp);
    command("  cat   /etc/about  ", kAbout);
    command("cats /etc/about", "error: unknown command\n");
    command("hex /etc/about", kAboutHex);
    command("cat /empty", "");
    command("hex /empty", "");
    command("", "");
    command("    ", "");
    command("help extra", "error: invalid arguments\n");
    command("cat", "error: invalid arguments\n");
    command("hex /etc/about extra", "error: invalid arguments\n");
    command("wat", "error: unknown command\n");
    command("cat /missing", "error: file not found\n");
    command("hex /etc/../about", "error: file not found\n");
    require_equal(capture.text(), expected, "commands, empty lines, spaces and errors preserve exact prompts");
}

void test_line_endings_and_backspace_delete() {
    Capture capture;
    KernelConsole console{capture.output()};
    console.start();
    feed(console, "\r\nhelp\rcat /etc/about\n\r\r\n");
    feed(console, "\b\x7fhelx\bp\n");
    feed(console, "hexX\x7f /etc/about\n");
    const std::string expected = std::string(kPrompt) + "\n" + std::string(kPrompt) +
        "help\n" + std::string(kHelp) + std::string(kPrompt) +
        "cat /etc/about\n" + std::string(kAbout) + std::string(kPrompt) +
        "\n" + std::string(kPrompt) + "\n" + std::string(kPrompt) +
        "helx\b \bp\n" + std::string(kHelp) + std::string(kPrompt) +
        "hexX\b \b /etc/about\n" + std::string(kAboutHex) + std::string(kPrompt);
    require_equal(capture.text(), expected,
                  "CR/LF/CRLF commit once, CR non-LF resumes input, BS/DEL edit and ignore empty input");
}

void test_capacity_rejection_and_recovery() {
    Capture capture;
    KernelConsole console{capture.output()};
    console.start();
    const std::string valid = "help" + std::string(KernelConsole::kLineCapacity - 4, ' ');
    require_equal(valid.size(), size_t{160}, "prepare an exactly 160-character valid command");
    feed(console, valid);
    console.feed('\n');
    feed(console, valid);
    console.feed(' ');
    feed(console, "\bignored\x7f\r\nhelp\n");
    const std::string expected = std::string(kPrompt) + valid + "\n" + std::string(kHelp) +
        std::string(kPrompt) + valid + "\nerror: line rejected\n" + std::string(kPrompt) +
        "help\n" + std::string(kHelp) + std::string(kPrompt);
    require_equal(capture.text(), expected,
                  "160 is accepted; byte 161 discards the whole line, editing cannot restore it, next line retries");
}

void test_invalid_bytes_discard_whole_line() {
    for (unsigned char invalid : std::array<unsigned char, 3>{0, 0xff, '\t'}) {
        Capture capture;
        KernelConsole console{capture.output()};
        console.start();
        feed(console, "help");
        console.feed(invalid);
        feed(console, "\bignored\x7f\r\nhelp\n");
        const std::string expected = std::string(kPrompt) + "help\nerror: line rejected\n" +
            std::string(kPrompt) + "help\n" + std::string(kHelp) + std::string(kPrompt);
        require_equal(capture.text(), expected,
                      "NUL/ff/TAB reject the entire line without echo or recovery by BS; CRLF and retry work");
    }
}

bool run_checked(const char* name, void (*test)()) {
    return run_case(name, [test] {
        PagePool<1> pages;
        const auto allocations = host_allocation_calls();
        const auto calls = host_call_counts();
        const auto available = pmm_available_pages();
        const auto& about = lookup("/etc/about");
        const auto& empty = lookup("/empty");
        const auto about_descriptor = about;
        const auto empty_descriptor = empty;
        std::array<unsigned char, 18> original{};
        std::copy(about.bytes.begin(), about.bytes.end(), original.begin());
        test();
        require_equal(host_allocation_calls(), allocations, "console and file views allocate no physical pages");
        require_equal(host_call_counts(), calls, "console and file views do not release, unmap or flush pages");
        require_equal(pmm_available_pages(), available, "console and file views preserve available pages");
        require(about.path.data() == about_descriptor.path.data() && about.path.size() == about_descriptor.path.size() &&
                about.bytes.data() == about_descriptor.bytes.data() && about.bytes.size() == about_descriptor.bytes.size() &&
                empty.path.data() == empty_descriptor.path.data() && empty.path.size() == empty_descriptor.path.size() &&
                empty.bytes.data() == empty_descriptor.bytes.data() && empty.bytes.size() == empty_descriptor.bytes.size() &&
                std::equal(about.bytes.begin(), about.bytes.end(), original.begin()),
                "console operations preserve permanent file descriptors and borrowed source bytes");
    });
}
}

int test_kernel_console() {
    if (!run_case("kernel heap: aligned blocks, exhaustion and buddy coalescing", test_buddy_arena)) {
        return -1;
    }
    if (!run_case("kernel heap: one PMM page reserved at initialization", [] {
        // Subsequent host PMM fixtures use separate buffers. Keep the heap page alive.
        static PagePool<2> heap_pages;
        const auto available = pmm_available_pages();
        require(tinyos::mm::initialize_heap(), "initialize kernel heap from the PMM");
        require_equal(pmm_available_pages(), available - 1, "heap consumes exactly one PMM page");
        require(tinyos::mm::initialize_heap(), "reuse the initialized heap");
        require_equal(pmm_available_pages(), available - 1, "reinitialization keeps the same page");
    })) {
        return -1;
    }
    if (!run_case("kernel heap: typed storage and object lifetime", test_heap_object_helpers)) {
        return -1;
    }
    if (!run_case("kernel string: direct construction, replacement and exhaustion",
                  test_kstring_construction_and_replacement)) {
        return -1;
    }
    if (!run_case("kernel memory: typed byte operations and overlap", test_kernel_memory_helpers) ||
        !run_case("kernel heap: resize, move and failure preservation", test_heap_reallocation)) {
        return -1;
    }

    bool passed = true;
    passed = run_checked("file view: cat binary 64+1 chunks and empty success", test_cat_binary_chunks_and_empty_file) && passed;
    passed = run_checked("file view: hex exact short tail and first-64-byte limit", test_hex_short_tail_and_preview_limit) && passed;
    passed = run_checked("kernel console: commands, whitespace and parse errors", test_commands_and_argument_errors) && passed;
    passed = run_checked("kernel console: line endings and BS/DEL editing", test_line_endings_and_backspace_delete) && passed;
    passed = run_checked("kernel console: 160/161 boundary, discard and retry", test_capacity_rejection_and_recovery) && passed;
    passed = run_checked("kernel console: invalid bytes discard whole lines and recover", test_invalid_bytes_discard_whole_line) && passed;
    return passed ? 0 : -1;
}
