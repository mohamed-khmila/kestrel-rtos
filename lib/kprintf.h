#ifndef KPRINTF_H
#define KPRINTF_H

#include <stdarg.h>

/* Provided by the platform (UART on target, stdout on host). */
void kputc(char c);

/* Tiny printf: %d %i %u %x %X %s %c %p %% with optional width and '0'/'-'. */
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void kvprintf(const char *fmt, va_list ap);

#endif
