#ifndef BSP_H
#define BSP_H

#include <stdint.h>

void bsp_putc(char c);
void bsp_puts(const char *s);
/* Terminate QEMU through ARM semihosting: 0 = success, else failure. */
void bsp_exit(int code) __attribute__((noreturn));

/* NVIC helpers used by the tests to raise a "hardware" interrupt. */
void bsp_irq_enable(unsigned irq, uint8_t prio);
void bsp_irq_trigger(unsigned irq);

#endif
