/*
 * Startup code and vector table for the LM3S6965 (QEMU lm3s6965evb).
 */
#include <stdint.h>

#include "bsp.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);
void HardFault_Handler(void);

#define WEAK_ALIAS __attribute__((weak, alias("Default_Handler")))
void NMI_Handler(void) WEAK_ALIAS;
void MemManage_Handler(void) WEAK_ALIAS;
void BusFault_Handler(void) WEAK_ALIAS;
void UsageFault_Handler(void) WEAK_ALIAS;
void SVC_Handler(void) WEAK_ALIAS;
void DebugMon_Handler(void) WEAK_ALIAS;
void PendSV_Handler(void) WEAK_ALIAS;
void SysTick_Handler(void) WEAK_ALIAS;
void IRQ0_Handler(void) WEAK_ALIAS;  /* GPIO port A */
void IRQ1_Handler(void) WEAK_ALIAS;  /* GPIO port B */
void IRQ2_Handler(void) WEAK_ALIAS;  /* GPIO port C */

typedef void (*vector_t)(void);

__attribute__((section(".isr_vector"), used)) const vector_t vector_table[16 + 46] = {
    (vector_t)(uintptr_t)&_estack,
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    0, 0, 0, 0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    IRQ0_Handler,
    IRQ1_Handler,
    IRQ2_Handler,
    /* remaining IRQs are zero-initialised: never enabled here */
};

void Reset_Handler(void)
{
    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }
    int rc = main();
    bsp_exit(rc);
}

void Default_Handler(void)
{
    bsp_puts("\n*** unexpected interrupt\n");
    bsp_exit(2);
}

void HardFault_Handler(void)
{
    bsp_puts("\n*** HardFault\n");
    bsp_exit(3);
}
