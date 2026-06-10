#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

#define GPIO_IO_BASE    0x1f000d0000UL
#define RIO_BASE        0x1f000e0000UL
#define PADS_BASE       0x1f000f0000UL

#define GPIO_BLOCK_SIZE 0x1000UL
#define RIO_BLOCK_SIZE  0x4000UL

#define GPIO_PIN        27
#define GPIO_MASK       (1u << GPIO_PIN)

#define GPIO_CTRL(n)    ((n) * 8 + 4)
#define FUNC_SIO        5

#define PADS_GPIO(n)    (0x04 + (n) * 4)

#define RIO_OUT         0x0000
#define RIO_OE          0x0004
#define RIO_IN_NOSYNC   0x0008

#define RIO_ALIAS_XOR   0x1000
#define RIO_ALIAS_SET   0x2000
#define RIO_ALIAS_CLR   0x3000

static volatile uint32_t *map_block(int fd, uint64_t phys, size_t size)
{
    void *p = mmap(NULL,
                   size,
                   PROT_READ | PROT_WRITE,
                   MAP_SHARED,
                   fd,
                   (off_t)phys);

    if (p == MAP_FAILED) {
        perror("mmap");
        return NULL;
    }

    return (volatile uint32_t *)p;
}

static void wr32(volatile uint32_t *base, uint32_t off, uint32_t val)
{
    *((volatile uint32_t *)((uint8_t *)base + off)) = val;
}

static uint32_t rd32(volatile uint32_t *base, uint32_t off)
{
    return *((volatile uint32_t *)((uint8_t *)base + off));
}

int main(void)
{
    int fd = open("/dev/mem", O_RDWR | O_SYNC);

    if (fd < 0) {
        perror("open /dev/mem");
        return 1;
    }

    volatile uint32_t *gpio_io = map_block(fd, GPIO_IO_BASE, GPIO_BLOCK_SIZE);
    volatile uint32_t *rio     = map_block(fd, RIO_BASE, RIO_BLOCK_SIZE);
    volatile uint32_t *pads    = map_block(fd, PADS_BASE, GPIO_BLOCK_SIZE);

    if (!gpio_io || !rio || !pads) {
        close(fd);
        return 1;
    }

    close(fd);

    // Configure pad
    wr32(pads, PADS_GPIO(GPIO_PIN), 0x12);

    // Select SIO function
    wr32(gpio_io, GPIO_CTRL(GPIO_PIN), FUNC_SIO);

    // Enable output
    wr32(rio, RIO_ALIAS_SET + RIO_OE, GPIO_MASK);

    printf("Baremetal GPIO test\n");

    while (1) {
        wr32(rio, RIO_ALIAS_SET + RIO_OUT, GPIO_MASK); // pin high
        usleep(500000);

        wr32(rio, RIO_ALIAS_CLR + RIO_OUT, GPIO_MASK); // pin low
        usleep(500000);
    }

    return 0;
}
