#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <sys/mman.h>

// Address Map
#define RP1_BASE        0x1f00000000ULL
#define UART_OFFSET     0x030000
#define UART_PHYS       (RP1_BASE + UART_OFFSET)
#define MAP_SIZE        4096

// PL011 Register Offsets
#define UARTDR          0x000
#define UARTFR          0x018
#define UARTIBRD        0x024
#define UARTFBRD        0x028
#define UARTLCR_H       0x02C
#define UARTCR          0x030

#define PERIPH_ID0      0xFE0
#define PERIPH_ID1      0xFE4

// Flag Register bits
#define FR_TXFF         (1 << 5)
#define FR_BUSY         (1 << 3)

// Control Register bits
#define CR_UARTEN       (1 << 0)
#define CR_TXE          (1 << 8)

static inline uint32_t reg_read(volatile uint8_t *base, uint32_t off)
{
    return *(volatile uint32_t *)(base + off);
}

static inline void reg_write(volatile uint8_t *base, uint32_t off, uint32_t val)
{
    *(volatile uint32_t *)(base + off) = val;
}

static int uart_putc(volatile uint8_t *uart, char c)
{
    int timeout = 1000000;

    while ((reg_read(uart, UARTFR) & FR_TXFF) && --timeout > 0) {
    }

    if (timeout <= 0)
        return -1;

    reg_write(uart, UARTDR, (uint32_t)c);
    return 0;
}

static int uart_puts(volatile uint8_t *uart, const char *str)
{
    while (*str) {
        if (*str == '\n') {
            if (uart_putc(uart, '\r') < 0)
                return -1;
        }

        if (uart_putc(uart, *str++) < 0)
            return -1;
    }

    return 0;
}

static void uart_flush(volatile uint8_t *uart)
{
    int timeout = 1000000;

    while ((reg_read(uart, UARTFR) & FR_BUSY) && --timeout > 0) {
    }
}

static void dump_state(volatile uint8_t *base, const char *label)
{
    uint32_t cr   = reg_read(base, UARTCR);
    uint32_t fr   = reg_read(base, UARTFR);
    uint32_t ibrd = reg_read(base, UARTIBRD);
    uint32_t fbrd = reg_read(base, UARTFBRD);
    uint32_t lcr  = reg_read(base, UARTLCR_H);
    uint32_t pid0 = reg_read(base, PERIPH_ID0) & 0xFF;
    uint32_t pid1 = reg_read(base, PERIPH_ID1) & 0xFF;

    printf("  [%s]\n", label);
    printf("  PeriphID : 0x%02X 0x%02X  %s\n", pid0, pid1,
           (pid0 == 0x11 && pid1 == 0x10) ? "(PL011 confirmed)" : "(NOT PL011!)");
    printf("  CR       : 0x%04X  UARTEN=%d  TXE=%d  RXE=%d\n",
           cr, !!(cr & 1), !!(cr & (1 << 8)), !!(cr & (1 << 9)));
    printf("  FR       : 0x%04X  BUSY=%d  TXFF=%d\n",
           fr, !!(fr & FR_BUSY), !!(fr & FR_TXFF));
    printf("  IBRD     : %u\n", ibrd);
    printf("  FBRD     : %u\n", fbrd);
    printf("  LCR_H    : 0x%02X  WLEN=%d-bit  FEN=%d\n",
           lcr, 5 + ((lcr >> 5) & 3), !!(lcr & (1 << 4)));

    if (ibrd > 0) {
        double divisor = ibrd + (fbrd / 64.0);
        double baud = 50000000.0 / (16.0 * divisor);
        printf("  Baud     : ~%.0f (assuming 50 MHz clock)\n", baud);
    } else {
        printf("  Baud     : NOT CONFIGURED (IBRD=0)\n");
    }

    printf("\n");
}

int main(void)
{
    // Open /dev/ttyAMA0 to wake up the UART
    int tty_fd = open("/dev/ttyAMA0", O_RDWR | O_NOCTTY | O_NONBLOCK);

    if (tty_fd < 0) {
        perror("Failed to open /dev/ttyAMA0");
        printf("Is the serial port enabled? (sudo raspi-config -> Interface)\n");
        return 1;
    }

    // Configure tty to 115200 baud, 8N1, raw mode
    struct termios tio;

    if (tcgetattr(tty_fd, &tio) == 0) {
        cfmakeraw(&tio);
        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);
        tio.c_cflag = CS8 | CLOCAL | CREAD | B115200;
        tcsetattr(tty_fd, TCSANOW, &tio);
    }

    usleep(50000);

    printf("  /dev/ttyAMA0 opened (fd=%d) - clock should be alive now.\n\n", tty_fd);

    // mmap UART registers
    int mem_fd = open("/dev/mem", O_RDWR | O_SYNC);

    if (mem_fd < 0) {
        perror("Failed to open /dev/mem (need root)");
        close(tty_fd);
        return 1;
    }

    volatile uint8_t *uart = (volatile uint8_t *)mmap(
        NULL,
        MAP_SIZE,
        PROT_READ | PROT_WRITE,
        MAP_SHARED,
        mem_fd,
        UART_PHYS);

    close(mem_fd);

    if (uart == MAP_FAILED) {
        perror("mmap failed");
        close(tty_fd);
        return 1;
    }

    printf("  Mapped UART @ phys 0x%llx -> virt %p\n\n",
           (unsigned long long)UART_PHYS, (void *)uart);

    dump_state(uart, "UART state after opening /dev/ttyAMA0");

    // Sanity check
    uint32_t cr = reg_read(uart, UARTCR);

    if (!(cr & CR_UARTEN)) {
        printf("ERROR: UARTEN still 0 after opening tty! Clock may not have started.\n");
        printf("Try: stty -F /dev/ttyAMA0 115200 raw\n");
        goto cleanup;
    }

    if (!(cr & CR_TXE)) {
        printf("ERROR: TXE not set - TX path not enabled.\n");
        goto cleanup;
    }

    printf("  UART is ENABLED and TX is ON - ready to transmit!\n\n");

    // Transmit directly via mmap
    printf("  Sending strings via mmap (direct register write)...\n");

    int ok = 0;
    ok |= uart_puts(uart, "\n");
    ok |= uart_puts(uart, "Baremetal UART test Successful\n");

    if (ok < 0) {
        printf("  TX TIMEOUT - FIFO never drained. Check config above.\n");
    } else {
        uart_flush(uart);
        printf("  TX complete! Check your serial terminal (115200 8N1).\n");
    }

    // cleanup
    printf("\n  Dumping final state:\n");
    dump_state(uart, "UART state after TX");

cleanup:
    munmap((void *)uart, MAP_SIZE);
    close(tty_fd);

    printf("  Done. ttyAMA0 closed - kernel may power down UART now.\n");
    return 0;
}
