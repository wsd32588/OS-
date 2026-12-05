#!/usr/bin/env python3
"""Verify the real task-creation failure branch in a temporary QEMU kernel."""

from pathlib import Path
import shutil
import subprocess
import tempfile


PROBE = r'''
#include "rollback_probe.hpp"

#include "drivers/uart.h"
#include "mm/physical/pmm.h"
#include "arch/riscv/vm_arch.h"
extern char __text_start[], __text_end[], __rodata_start[], __rodata_end[], __data_start[], __data_end[];

static const Sv39PageTable *g_probe_root;
static unsigned int g_probe_root_free_attempts;

extern "C" int __real_pmm_free_page(void *page);

extern "C" int __wrap_pmm_free_page(void *page) {
    if (page == g_probe_root) {
        ++g_probe_root_free_attempts;
    }
    return __real_pmm_free_page(page);
}

static void probe_fail(const char *message) {
    uart_puts("[task rollback] FAIL ");
    uart_puts(message);
    uart_putchar('\n');
    for (;;) {
        asm volatile("wfi");
    }
}

static void probe_fill_task_slots(void) {
    /* Fill through the actual API, without duplicating MAX_TASKS. */
    for (unsigned int added = 0; added < 16; ++added) {
        if (task_create(task_b) < 0) {
            if (added == 0) {
                probe_fail("no spare slot for the additional kernel task");
            }
            return;
        }
    }
    probe_fail("task capacity exceeds probe limit");
}

static void probe_check_prepared(const UserAddressSpace& space, unsigned long initial_pages) {
    const UserMemory& memory = space.user_memory;
    if (space.root == nullptr || space.root == g_probe_root || memory.root != space.root ||
        space.kernel_root != g_probe_root || memory.page_count < 3 ||
        memory.page_count > USER_MEMORY_MAX_PAGE ||
        pmm_available_pages() + memory.page_count + 3 != initial_pages) {
        probe_fail("candidate pages and private page tables");
    }
    for (size_t i = 0; i < memory.page_count; ++i) {
        const auto& page = memory.pages[i];
        uint64_t pa = 0, flags = 0;
        const uint64_t access = i == 0 ? SV39_PTE_X : (SV39_PTE_W | SV39_PTE_D);
        const uint64_t expected = SV39_PTE_V | SV39_PTE_U | SV39_PTE_R | SV39_PTE_A | access;
        if (space.root->query(page.virtual_address, &pa, &flags) != SV39_OK ||
            pa != (uintptr_t)page.physical_page || flags != expected) {
            probe_fail("candidate mapping or permissions");
        }
    }
}

static void probe_check_identity_range(
    const Sv39PageTable *root, uintptr_t start, uintptr_t end, uint64_t flags
) {
    for (uintptr_t address = start; address < end; address += SV39_PAGE_SIZE) {
        if (!identity_mapping_is_present(root, address, flags)) {
            probe_fail("kernel identity mapping changed");
        }
    }
}

static void probe_check_cleanup(
    const Sv39PageTable *root, const UserAddressSpace& candidate,
    unsigned long initial_pages, uint64_t original_satp
) {
    uint64_t pa = 0;
    uint64_t flags = 0;
    if (!candidate.empty() ||
        pmm_available_pages() != initial_pages ||
        sv39_query_page(root, DEMO_USER_CODE_ADDRESS, &pa, &flags) != SV39_ERR_NOT_MAPPED ||
        sv39_query_page(root, DEMO_USER_STACK_ADDRESS, &pa, &flags) != SV39_ERR_NOT_MAPPED ||
        root->entries[sv39_vpn_index(DEMO_USER_CODE_ADDRESS, 2)] != 0 ||
        g_probe_root_free_attempts != 0 || sv39_read_satp() != original_satp) {
        probe_fail("caller cleanup result/pages/descriptor/root");
    }
    const uint64_t text_flags = SV39_PTE_R | SV39_PTE_X | SV39_PTE_A;
    const uint64_t rodata_flags = SV39_PTE_R | SV39_PTE_A;
    const uint64_t writable_flags = SV39_PTE_R | SV39_PTE_W | SV39_PTE_A | SV39_PTE_D;
    probe_check_identity_range(root, (uintptr_t)__text_start, (uintptr_t)__text_end,
                               text_flags);
    probe_check_identity_range(root, (uintptr_t)__rodata_start, (uintptr_t)__rodata_end,
                               rodata_flags);
    probe_check_identity_range(root, (uintptr_t)__data_start, (uintptr_t)__data_end,
                               writable_flags);
    if (!identity_mapping_is_present(root, (uintptr_t)root, writable_flags) ||
        !identity_mapping_is_present(root, UINT64_C(0x10000000), writable_flags)) {
        probe_fail("root/UART identity mapping changed");
    }
    uart_puts("[task rollback] PASS candidate pages restored; descriptor empty; root preserved\n");
}
'''


def replace_once(source: str, anchor: str, replacement: str) -> str:
    if source.count(anchor) != 1:
        raise SystemExit(f"Cannot locate unique kernel probe anchor: {anchor!r}")
    return source.replace(anchor, replacement, 1)


def instrument(source: str) -> str:
    definition = "int boot_create_tasks(const Sv39PageTable* kernel_root) {"
    source = replace_once(source, definition, PROBE + "\n" + definition)
    preparation = "    UserAddressSpace candidate{};"
    source = replace_once(source, preparation, """    g_probe_root = kernel_root;
    const auto initial_pages = pmm_available_pages();
    const auto initial_satp = sv39_read_satp();
""" + preparation)
    source = replace_once(source, "[&candidate]", "[&]")
    cleanup = 'PANIC_KERNEL("boot user space cleanup failed");\n        }'
    source = replace_once(source, cleanup, cleanup + """
        probe_check_cleanup(kernel_root, candidate, initial_pages, initial_satp);""")
    creation = "    const int pid = task_create_user("
    source = replace_once(source, creation, """    probe_fill_task_slots();
    probe_check_prepared(candidate, initial_pages);
    const UserAddressSpace original = candidate;
""" + creation)
    failure = "    if (pid < 0) {"
    source = replace_once(source, failure, """    if (pid != -1 ||
        candidate.root != original.root || candidate.kernel_root != original.kernel_root ||
        !same_user_memory(candidate.user_memory, original.user_memory)) {
        probe_fail("actual user creation must fail and preserve caller descriptor");
    }
    uart_puts("[task rollback] PASS full slots reject user task; caller descriptor preserved\\n");
""" + failure)
    return source


def run() -> None:
    repository = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="tinyos-task-rollback-") as temporary:
        workspace = Path(temporary)
        for name in ("mk", "freestanding", "include", "kernel", "user", "lib"):
            shutil.copytree(repository / name, workspace / name,
                            ignore=shutil.ignore_patterns("*.o", "*.d", "build"))
        shutil.copy2(repository / "Makefile", workspace / "Makefile")
        shutil.copy2(repository / "test/rollback_probe.hpp", workspace / "kernel/boot/private")
        stages = workspace / "kernel/boot/private/boot_tasks.cpp"
        stages.write_text(instrument(stages.read_text()))

        linker = "--wrap=pmm_free_page"
        build = subprocess.run(["make", "-j4", "CONSOLE_MODE=user", f"KERNEL_LDFLAGS={linker}"], cwd=workspace,
                               capture_output=True, text=True, timeout=60)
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
            if "[task rollback]" in line or "Boot task creation failed." in line:
                print(line)
        required = (
            "[task rollback] PASS full slots reject user task; caller descriptor preserved",
            "Boot task creation failed.",
            "[task rollback] PASS candidate pages restored; descriptor empty; root preserved",
        )
        if (any(marker not in output for marker in required) or
                "[FAIL]" in output or "[task rollback] FAIL" in output or
                "[user fault]" in output or "Starting preemptive scheduler" in output):
            print(output[-3000:])
            raise SystemExit("Task-creation failure or caller rollback verification failed.")
        print("[PASS] task-slot exhaustion and actual kernel_main caller rollback")


if __name__ == "__main__":
    try:
        run()
    except (OSError, subprocess.TimeoutExpired) as error:
        raise SystemExit(f"Task rollback verification could not run: {error}") from error
