#pragma once
#include <stdint.h>
static inline uint8_t qadd8(uint8_t a, uint8_t b) { return a+b > 255 ? 255 : a+b; }
static inline uint8_t qsub8(uint8_t a, uint8_t b) { return a < b ? 0 : a-b; }
