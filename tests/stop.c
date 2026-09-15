// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "lpm.h"
#include <assert.h>
#include <stdio.h>
matrix_row_t matrix[MATRIX_ROWS], raw_matrix[MATRIX_ROWS];
struct test_scb test_scb;
struct test_pwr test_pwr;
static uint32_t primask;
static unsigned wfi_count;
static bool pins[64], edge_after_check, irq_pending;
uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask=1; }
void __set_PRIMASK(uint32_t value) { primask=value; }
void __DSB(void) {
    assert(primask==1);
    if (edge_after_check) irq_pending=true;
}
void __WFI(void) { assert(primask==1); ++wfi_count; }
void __ISB(void) {}
bool gpio_read_pin(uint8_t pin) { assert(primask==1 && pin<64); return pins[pin]; }
int main(void) {
    memset(pins,true,sizeof(pins));
    assert(lpm_set(PM_STOP)); lpm_standby(PM_STOP); assert(wfi_count==1 && !primask);
    assert(!(SCB->SCR & SCB_SCR_SLEEPDEEP_Msk)); lpm_set(PM_RUN);
    for (uint8_t row=0; row<MATRIX_ROWS; ++row) {
        pins[20+row]=false; lpm_standby(PM_STOP); assert(wfi_count==1); pins[20+row]=true;
        raw_matrix[row]=1; lpm_standby(PM_STOP); assert(wfi_count==1); raw_matrix[row]=0;
        matrix[row]=1; lpm_standby(PM_STOP); assert(wfi_count==1); matrix[row]=0;
    }
    pins[LKBT51_INT_INPUT_PIN]=false; lpm_standby(PM_STOP); assert(wfi_count==1);
    pins[LKBT51_INT_INPUT_PIN]=true;
    edge_after_check=true; lpm_standby(PM_STOP); assert(irq_pending && wfi_count==2 && !primask);
    primask=1; lpm_standby(PM_STOP); assert(primask==1); // Preserve caller masking state.
    puts("raw/debounced matrix, held-low wake inputs and interrupt-masked WFI boundary: PASS");
}
