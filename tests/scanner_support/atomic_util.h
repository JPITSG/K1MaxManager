#pragma once
#include "quantum.h"
bool test_lock(void);
void test_unlock(bool *previous);
#define ATOMIC_BLOCK_RESTORESTATE for (bool previous __attribute__((cleanup(test_unlock)))=test_lock(), once=true; once; once=false)
#define ATOMIC_BLOCK_FORCEON ATOMIC_BLOCK_RESTORESTATE
