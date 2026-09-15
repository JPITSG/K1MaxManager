#pragma once
#include "quantum.h"
enum { TRANSPORT_USB=1, TRANSPORT_BLUETOOTH=2, TRANSPORT_P2P4=4 };
uint8_t get_transport(void);
