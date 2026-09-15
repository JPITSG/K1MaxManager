RGB_MATRIX_EFFECT(TEST_A)
RGB_MATRIX_EFFECT(TEST_B)
#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS
static bool TEST_A(effect_params_t *params) { return test_render_chunk(params, 1); }
static bool TEST_B(effect_params_t *params) { return test_render_chunk(params, 2); }
#endif
#include "solid_color_anim.h"
