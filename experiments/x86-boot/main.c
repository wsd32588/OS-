extern void debug_putchar(unsigned char byte);

static unsigned int message_offset;

void kernel_main(void) {
    static const unsigned char message[] = "x86: reached C\n";

    for (; message_offset < sizeof(message) - 1; ++message_offset) {
        debug_putchar(message[message_offset]);
    }
}
