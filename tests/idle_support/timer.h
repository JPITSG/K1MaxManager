#pragma once
#include <stdint.h>
typedef uint16_t fast_timer_t;
uint32_t timer_read32(void);
uint16_t timer_read(void);
void timer_init(void);
void timer_clear(void);
void timer_save(void);
void timer_restore(void);
static inline fast_timer_t timer_read_fast(void) { return timer_read(); }
static inline fast_timer_t timer_elapsed_fast(fast_timer_t then) { return timer_read_fast()-then; }
