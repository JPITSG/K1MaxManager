// Host model of the ChibiOS lock/thread boundary, not of the idle policy.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define CH_CFG_ST_RESOLUTION 32
#define CH_CFG_ST_FREQUENCY 100000U
#define CH_CFG_ST_TIMEDELTA 2
#define TIME_I2MS(t) ((uint32_t)(((uint64_t)(t)*1000+CH_CFG_ST_FREQUENCY-1)/CH_CFG_ST_FREQUENCY))
#define TIME_IMMEDIATE 0
#define MSG_OK 0
#define MSG_TIMEOUT -1
typedef uint32_t sysinterval_t;
typedef bool syssts_t;
typedef void *thread_reference_t;
uint32_t chVTGetSystemTimeX(void);
void chSysLock(void);
void chSysUnlock(void);
void chSysLockFromISR(void);
void chSysUnlockFromISR(void);
syssts_t chSysGetStatusAndLockX(void);
void chSysRestoreStatusX(syssts_t status);
void chThdResumeI(thread_reference_t *ref, int msg);
int chThdSuspendTimeoutS(thread_reference_t *ref, sysinterval_t timeout);
