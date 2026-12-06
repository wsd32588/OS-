#include "arch/riscv/trap.h"
#include "arch/riscv/plic.h"
#include "console/console_irq.h"
#include "drivers/uart.h"
#include "task/timer.h"
#include "task/sched.h"
#include "task/syscall.h"
extern void trap_entry(void);

#define SCAUSE_INTERRUPT_BIT    (1UL << 63)
#define SCAUSE_CODE_MASK        (~SCAUSE_INTERRUPT_BIT)
#define SSTATUS_SPP             (1UL << 8)

#define EXCEPTION_ILLEGAL_INSTRUCTION       2
#define EXCEPTION_USER_ECALL                8
#define EXCEPTION_INSTRUCTION_PAGE_FAULT    12
#define EXCEPTION_LOAD_PAGE_FAULT           13
#define EXCEPTION_STORE_PAGE_FAULT          15

#define IRQ_S_TIMER 5
#define IRQ_S_EXTERNAL 9
#define SIE_SEIE (1UL << 9)

void trap_init(void) {
    unsigned long addr = (unsigned long)trap_entry;

    asm volatile(
        "csrw sscratch, zero\n"
        "csrw stvec, %0"
        :
        : "r"(addr)
        : "memory"
    );
}

void trap_enable_external_irq(void) {
    asm volatile("fence iorw, iorw" ::: "memory");
    asm volatile("csrs sie, %0" : : "r"(SIE_SEIE) : "memory");
}

static struct trap_frame* handle_external_irq(struct trap_frame* frame) {
    const uint32_t source = plic_claim();
    if (source == 0) {
        return frame;
    }

    bool input_added = false;
    if (source == PLIC_UART_IRQ) {
        enum { kUartIrqReadLimit = 32 };
        for (unsigned int i = 0; i < kUartIrqReadLimit; ++i) {
            const int byte = uart_try_getchar();
            if (byte < 0) {
                break;
            }
            // Drain the device even when the input queue is full.
            if (console_enqueue_irq_byte((unsigned char)byte)) {
                input_added = true;
            }
        }
    }
    plic_complete(source);
    return input_added ? sched_on_console_input(frame) : frame;
}

static int is_user_fault(unsigned long code) {
    return
        code == EXCEPTION_ILLEGAL_INSTRUCTION ||
        code == EXCEPTION_INSTRUCTION_PAGE_FAULT ||
        code == EXCEPTION_LOAD_PAGE_FAULT ||
        code == EXCEPTION_STORE_PAGE_FAULT;
}

struct trap_frame* trap_handler(struct trap_frame* frame) {
    sched_recycle_pending_task();
    unsigned long scause =
        frame->scause;

    unsigned long is_interrupt =
        scause & SCAUSE_INTERRUPT_BIT;

    unsigned long code =
        scause & SCAUSE_CODE_MASK;

    if (is_interrupt &&
        code == IRQ_S_TIMER) {
        timer_set_next();

#if TINYOS_KERNEL_TRACE
        if ((frame->sstatus & SSTATUS_SPP) == 0) {
            uart_puts("[timer] tick in U-mode\n");
        } else {
            uart_puts("[timer] tick in S-mode\n");
        }
#endif

        return sched_on_timer(frame);
    }

    if (is_interrupt && code == IRQ_S_EXTERNAL) {
        return handle_external_irq(frame);
    }

    if (!is_interrupt &&
        code == EXCEPTION_USER_ECALL) {
        return syscall_handle(frame);
    }

    if (!is_interrupt &&
        (frame->sstatus & SSTATUS_SPP) == 0 &&
        is_user_fault(code)) {
            return sched_on_user_fault(frame);
        }

    uart_puts("\n=== TRAP ===\n");

    uart_puts("scause = ");
    uart_put_hex(frame->scause);
    uart_putchar('\n');

    uart_puts("sepc = ");
    uart_put_hex(frame->sepc);
    uart_putchar('\n');

    uart_puts("stval = ");
    uart_put_hex(frame->stval);
    uart_putchar('\n');

    if (!is_interrupt &&
        code == 2) {
        uart_puts("Illegal instruction\n");
    }

    uart_puts("kernel halt.\n");

    for (;;) {
        asm volatile("wfi");
    }
}
