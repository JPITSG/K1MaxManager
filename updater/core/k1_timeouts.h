// SPDX-License-Identifier: MIT
#pragma once
#include "k1_solar.h"
#include "../../firmware/k1max_ansi_rgb/app/timeouts.h"

#ifdef __cplusplus
extern "C" {
#endif
bool k1_timeout_parse(const char *hours,const char *minutes,const char *seconds,solar_record *out);
const char *k1_timeout_exchange(const k1_ble_io *io,uint32_t nonce,k1_settings_job *job);
#ifdef __cplusplus
}
#endif
