// SPDX-License-Identifier: MIT
#pragma once
#include "k1_ble.h"
#include "../../firmware/k1max_ansi_rgb/app/solar.h"

#ifdef __cplusplus
extern "C" {
#endif

enum settings_action { SOLAR_FETCH, SOLAR_WRITE, SOLAR_ERASE, TIMEOUT_FETCH, TIMEOUT_WRITE };
typedef struct {
    enum settings_action action;
    solar_record expected, value;
    bool invalid;
} k1_settings_job;

// The editor never needs locale-dependent floating point or filesystem I/O.
bool k1_solar_parse(const char *latitude,const char *longitude,const char *seconds,solar_record *record);
const char *k1_solar_exchange(const k1_ble_io *io,uint32_t nonce,k1_settings_job *job);

#ifdef __cplusplus
}
#endif
