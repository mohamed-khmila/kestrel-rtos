/*
 * A deliberately small printf so that target images do not pull in newlib.
 */
#include "kprintf.h"

#include <stdint.h>

static void put_padded(const char *s, int len, int width, char pad, int left)
{
    if (!left) {
        for (int i = len; i < width; i++) {
            kputc(pad);
        }
    }
    for (int i = 0; i < len; i++) {
        kputc(s[i]);
    }
    if (left) {
        for (int i = len; i < width; i++) {
            kputc(' ');
        }
    }
}

static int utoa_rev(unsigned long v, unsigned base, int upper, char *buf)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    do {
        buf[n++] = digits[v % base];
        v /= base;
    } while (v != 0);
    return n;
}

void kvprintf(const char *fmt, va_list ap)
{
    char tmp[24];
    char out[24];

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            kputc(*fmt);
            continue;
        }
        fmt++;
        int left = 0;
        char pad = ' ';
        int width = 0;
        if (*fmt == '-') {
            left = 1;
            fmt++;
        }
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt++ - '0');
        }
        int is_long = 0;
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
        }

        switch (*fmt) {
        case 'd':
        case 'i': {
            long v = is_long ? va_arg(ap, long) : va_arg(ap, int);
            int neg = v < 0;
            unsigned long u = neg ? (unsigned long)(-(v + 1)) + 1u : (unsigned long)v;
            int n = utoa_rev(u, 10, 0, tmp);
            int k = 0;
            if (neg) {
                out[k++] = '-';
            }
            while (n) {
                out[k++] = tmp[--n];
            }
            put_padded(out, k, width, pad, left);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'p': {
            unsigned long u;
            if (*fmt == 'p') {
                u = (unsigned long)(uintptr_t)va_arg(ap, void *);
            } else {
                u = is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            }
            unsigned base = (*fmt == 'u') ? 10u : 16u;
            int n = utoa_rev(u, base, *fmt == 'X', tmp);
            int k = 0;
            while (n) {
                out[k++] = tmp[--n];
            }
            put_padded(out, k, width, pad, left);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (s == 0) {
                s = "(null)";
            }
            int len = 0;
            while (s[len]) {
                len++;
            }
            put_padded(s, len, width, ' ', left);
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            put_padded(&c, 1, width, ' ', left);
            break;
        }
        case '%':
            kputc('%');
            break;
        default:
            kputc('%');
            kputc(*fmt);
            break;
        }
        if (*fmt == 0) {
            break;
        }
    }
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}
