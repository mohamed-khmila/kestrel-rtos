/*
 * Board support: UART0 console, semihosting exit, NVIC helpers and the
 * small libc subset that GCC may emit calls to in freestanding builds.
 */
#include <stddef.h>
#include <stdint.h>

#include "bsp.h"

#define UART0_DR (*(volatile uint32_t *)0x4000C000u)
#define UART0_FR (*(volatile uint32_t *)0x4000C018u)
#define UART_FR_TXFF (1u << 5)

#define NVIC_ISER0 (*(volatile uint32_t *)0xE000E100u)
#define NVIC_ISPR0 (*(volatile uint32_t *)0xE000E200u)
#define NVIC_IPR ((volatile uint8_t *)0xE000E400u)

/* QEMU's lm3s6965evb clocks the core (and SysTick) at 12 MHz by default. */
uint32_t k_port_cpu_hz = 12000000u;

void bsp_putc(char c)
{
    if (c == '\n') {
        bsp_putc('\r');
    }
    while (UART0_FR & UART_FR_TXFF) {
    }
    UART0_DR = (uint32_t)(uint8_t)c;
}

void bsp_puts(const char *s)
{
    while (*s) {
        bsp_putc(*s++);
    }
}

void bsp_exit(int code)
{
    /* SYS_EXIT (0x18) with ADP_Stopped_ApplicationExit (0x20026) makes
     * QEMU exit with status 0; any other reason exits with status 1. */
    register uint32_t r0 __asm("r0") = 0x18u;
    register uint32_t r1 __asm("r1") = code == 0 ? 0x20026u : 0x20023u;
    __asm volatile("bkpt 0xAB" ::"r"(r0), "r"(r1) : "memory");
    for (;;) {
    }
}

void bsp_irq_enable(unsigned irq, uint8_t prio)
{
    NVIC_IPR[irq] = prio;
    NVIC_ISER0 = 1u << irq;
}

void bsp_irq_trigger(unsigned irq)
{
    NVIC_ISPR0 = 1u << irq;
    __asm volatile("dsb\n\tisb" ::: "memory");
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = dst;
    while (n--) {
        *d++ = (uint8_t)c;
    }
    return dst;
}

/* Console output for kprintf. */
void kputc(char c)
{
    bsp_putc(c);
}
