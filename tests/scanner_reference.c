// Build the pinned, unmodified scanner as an independent raw-matrix oracle.
#define matrix_init reference_init
#define matrix_scan reference_scan
#define matrix reference_cooked
#define raw_matrix reference_raw
#define debounce reference_debounce
#define debounce_init reference_debounce_init
#include "qmk_reference_matrix.c"
