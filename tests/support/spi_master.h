#pragma once
#include <stdbool.h>
#include <stdint.h>
#define SPI_STATUS_SUCCESS 0
bool spi_start(uint8_t pin, bool lsb, uint8_t mode, uint16_t divisor);
void spi_stop(void);
void spi_init(void);
int spi_transmit(const uint8_t *data, uint16_t length);
void gpio_set_pin_output_push_pull(uint8_t pin);
void gpio_write_pin_high(uint8_t pin);
void gpio_write_pin_low(uint8_t pin);
