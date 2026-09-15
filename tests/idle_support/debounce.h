#pragma once
#include "quantum.h"
bool debounce(matrix_row_t *raw, matrix_row_t *cooked, uint8_t rows, bool changed);
void debounce_init(uint8_t rows);
