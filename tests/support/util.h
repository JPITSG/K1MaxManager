#pragma once
#include <stdint.h>
#define PACKED __attribute__((packed))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
typedef uint8_t pin_t;
