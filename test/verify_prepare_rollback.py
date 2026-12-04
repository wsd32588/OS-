#!/usr/bin/env python3
"""Exercise the actual user-memory setup in a temporary QEMU kernel."""

from pathlib import Path
import shutil
import subprocess
import tempfile


PROBE = r'''
#include "rollback_probe.hpp"

static unsigned int g_probe_alloc_failure;
static unsigned int g_probe_alloc_calls;
static unsigned int g_probe_flush_failure;
static unsigned int g_probe_flush_calls;

extern "C" void *__real_pmm_alloc_page(void);
extern "C" int __real_sv39_flush_page(uint64_t virtual_address);

extern "C" void *__wrap_pmm_alloc_page(void) {
    if (g_probe_alloc_failure != 0 &&
        ++g_probe_alloc_calls == g_probe_alloc_failure) {
        return NULL;
    }
    return __real_pmm_alloc_page();
}

extern "C" int __wrap_sv39_flush_page(uint64_t virtual_address) {
    if (g_probe_flush_failure != 0 &&
        ++g_probe_flush_calls == g_probe_flush_failure) {
        return SV39_ERR_INVALID_ARGUMENT;
    }
    return __real_sv39_flush_page(virtual_address);
}

static int load_fixture(Sv39PageTable *root, UserMemory *output) {
    const size_t length = (uintptr_t)user_elf_end - (uintptr_t)user_elf_start;
    UserElfLayout elf{};
    if (user_elf_parse(user_elf_start, length, &elf) != USER_ELF_OK) {
        return SV39_ERR_INVALID_ARGUMENT;
    }
    const UserMemoryLayout layout{DEMO_USER_CODE_ADDRESS, DEMO_USER_STACK_ADDRESS,
                                  DEMO_USER_DATA_ADDRESS};
    return user_memory_load_elf(root, user_elf_start, length, &elf, &layout, output);
}

static int probe_check_result(
    int actual, int expected, unsigned long before,
    const UserMemory *output, const UserMemory *original
) {
    if (actual != expected || pmm_available_pages() != before ||
        !same_user_memory(*output, *original)) {
        uart_puts("[rollback] FAIL result/pages/output: ");
        uart_put_hex((unsigned long)actual);
        uart_putchar('/');
        uart_put_hex(pmm_available_pages());
        uart_putchar('/');
        uart_put_hex(before);
        uart_putchar('\n');
        return -1;
    }
    return 0;
}

static int probe_check_missing(Sv39PageTable *root, uint64_t address) {
    uint64_t physical_address = 0;
    uint64_t flags = 0;
    if (sv39_query_page(root, address, &physical_address, &flags) !=
        SV39_ERR_NOT_MAPPED) {
        uart_puts("[rollback] FAIL unexpected user mapping\n");
        return -1;
    }
    return 0;
}

static int probe_prepare_rollback(Sv39PageTable *root) {
    /* Sentinel fields expose any writes to output on a failed call. */
    const UserMemory original = {
        .root = root, .page_count = 1, .pages = {{123, nullptr}}
    };
    uint64_t physical_address = 0;
    uint64_t flags = 0;
    const unsigned long initial_pages = pmm_available_pages();
    unsigned int root_index = sv39_vpn_index(DEMO_USER_CODE_ADDRESS, 2);
    if (root->entries[root_index] != 0) {
        uart_puts("[rollback] FAIL user branch must initially be absent\n");
        return -1;
    }

    /* Three leaf pages for this fixture plus two levels of page tables. */
    for (unsigned int failure = 1; failure <= 5; ++failure) {
        UserMemory output = original;
        g_probe_alloc_calls = 0;
        g_probe_alloc_failure = failure;
        int result = load_fixture(root, &output);
        g_probe_alloc_failure = 0;
        if (g_probe_alloc_calls < failure ||
            probe_check_result(result, SV39_ERR_NO_MEMORY, initial_pages,
                               &output, &original) != 0 ||
            probe_check_missing(root, DEMO_USER_CODE_ADDRESS) != 0 ||
            probe_check_missing(root, DEMO_USER_STACK_ADDRESS) != 0 ||
            root->entries[root_index] != 0) {
            return -1;
        }
        uart_puts("[rollback] PASS allocation failure ");
        uart_put_hex(failure);
        uart_putchar('\n');
    }

    for (unsigned int failure = 1; failure <= 3; ++failure) {
        UserMemory output = original;
        g_probe_flush_calls = 0;
        g_probe_flush_failure = failure;
        int result = load_fixture(root, &output);
        g_probe_flush_failure = 0;
        if (g_probe_flush_calls < failure ||
            probe_check_result(result, SV39_ERR_INVALID_ARGUMENT, initial_pages,
                               &output, &original) != 0 ||
            probe_check_missing(root, DEMO_USER_CODE_ADDRESS) != 0 ||
            probe_check_missing(root, DEMO_USER_STACK_ADDRESS) != 0 ||
            root->entries[root_index] != 0) {
            return -1;
        }
        uart_puts("[rollback] PASS flush failure ");
        uart_put_hex(failure);
        uart_putchar('\n');
    }

    const uint64_t addresses[3] = {
        DEMO_USER_CODE_ADDRESS, DEMO_USER_STACK_ADDRESS, DEMO_USER_DATA_ADDRESS
    };
    const uint64_t foreign_flags = SV39_PTE_U | SV39_PTE_R | SV39_PTE_A;
    for (unsigned int conflict = 0; conflict < 3; ++conflict) {
        void *foreign_page = pmm_alloc_page();
        if (foreign_page == NULL ||
            sv39_map_page(root, addresses[conflict],
                          (uint64_t)(uintptr_t)foreign_page, foreign_flags) != SV39_OK ||
            sv39_flush_page(addresses[conflict]) != SV39_OK) {
            uart_puts("[rollback] FAIL conflict setup\n");
            return -1;
        }
        unsigned long before = pmm_available_pages();
        UserMemory output = original;
        int result = load_fixture(root, &output);
        if (probe_check_result(result, SV39_ERR_ALREADY_MAPPED, before,
                               &output, &original) != 0 ||
            sv39_query_page(root, addresses[conflict],
                            &physical_address, &flags) != SV39_OK ||
            physical_address != (uint64_t)(uintptr_t)foreign_page ||
            flags != (foreign_flags | SV39_PTE_V)) {
            uart_puts("[rollback] FAIL foreign mapping changed\n");
            return -1;
        }
        for (unsigned int i = 0; i < 3; ++i) {
            if (i != conflict && probe_check_missing(root, addresses[i]) != 0) return -1;
        }
        if (sv39_unmap_page(root, addresses[conflict]) != SV39_OK ||
            sv39_flush_page(addresses[conflict]) != SV39_OK ||
            pmm_free_page(foreign_page) != 0 ||
            sv39_reclaim_empty_tables(root, addresses[conflict]) != SV39_OK ||
            pmm_available_pages() != initial_pages ||
            root->entries[root_index] != 0) {
            uart_puts("[rollback] FAIL conflict teardown\n");
            return -1;
        }
        uart_puts("[rollback] PASS mapping conflict ");
        uart_put_hex(conflict);
        uart_putchar('\n');
    }
    uart_puts("[rollback] PASS all 11 failure cases\n");
    return 0;
}
'''


def run() -> None:
    repository = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="tinyos-prepare-rollback-") as temporary:
        workspace = Path(temporary)
        for name in ("mk", "freestanding", "include", "kernel", "user", "lib"):
            shutil.copytree(repository / name, workspace / name,
                            ignore=shutil.ignore_patterns("*.o", "*.d", "build"))
        shutil.copy2(repository / "Makefile", workspace / "Makefile")

        shutil.copy2(repository / "test/rollback_probe.hpp", workspace / "kernel/boot/private")
        stages = workspace / "kernel/boot/private/boot_stages.cpp"
        source = stages.read_text()
        definition = "void boot_console(unsigned long hart_id, const void* device_tree) {"
        call = "    if (boot_create_tasks("
        if source.count(definition) != 1 or source.count(call) != 1:
            raise SystemExit("Cannot locate the current kernel setup; update probe anchors.")
        source = source.replace(definition, PROBE + "\n" + definition)
        source = source.replace(call, """    UserAddressSpace probe_space{};
    if (user_address_space_create(kernel_root, &probe_space) != SV39_OK ||
        probe_prepare_rollback(probe_space.root) != 0 ||
        user_address_space_release(&probe_space) != SV39_OK) {
        uart_puts("[rollback] FAIL suite stopped\\n");
        for (;;) {
            asm volatile("wfi");
        }
    }

""" + call)
        stages.write_text(source)

        # Fixed one-page data segment; the normal user entry exits after the probe.
        (workspace / "user/shell/main.c").write_text(
            "static volatile int status;\nint main(void) { return status; }\n")
        linker = "--wrap=pmm_alloc_page --wrap=sv39_flush_page"
        build = subprocess.run(["make", "-j4", "CONSOLE_MODE=user", "KERNEL_TRACE=1",
                                "USER_SHELL_OBJS=", f"KERNEL_LDFLAGS={linker}"], cwd=workspace,
                               capture_output=True, text=True)
        if build.returncode != 0:
            raise SystemExit(build.stdout + build.stderr)

        process = subprocess.Popen(
            ["qemu-system-riscv64", "-machine", "virt", "-m", "128M",
             "-nographic", "-bios", "default", "-kernel", "build/kernel.elf"],
            cwd=workspace, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            output, _ = process.communicate(timeout=8)
        except subprocess.TimeoutExpired:
            process.terminate()
            output, _ = process.communicate(timeout=5)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()

        for line in output.splitlines():
            if "[rollback]" in line or "[task] user exit id=" in line:
                print(line)
        success = "[rollback] PASS all 11 failure cases"
        after_exit = output.partition("[task] user exit id=")[2]
        if (success not in output or "[rollback] FAIL" in output or
                "setup failed" in output or "release failed" in output or
                "[user fault]" in output or after_exit.count("[timer] tick in S-mode") < 2):
            print(output[-3000:])
            raise SystemExit("Rollback or subsequent normal scheduling failed.")
        print("[PASS] rollback suite and normal exit followed by timer scheduling")


if __name__ == "__main__":
    run()
