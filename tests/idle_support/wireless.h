#pragma once
#include "quantum.h"
enum { WT_DISCONNECTED, WT_CONNECTED, WT_PAIRING, WT_RECONNECTING, WT_SUSPEND };
uint8_t wireless_get_state(void);
