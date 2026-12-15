// Device-less receiver for the service check. No operation may enter an
// update, change lighting, or write a byte of flash.
#include "radio_install.h"
#include <assert.h>

int service_reply(const uint8_t input[20],uint8_t reply[8],unsigned slot) {
    static const k1_boot_policy policy={.tag="K1BOOT4",.version=5};
    static uint8_t storage[1024];
    storage[K1_CONFIRM]=slot==2 ? 255 : 0;
    ota_device dev={&policy,NULL,NULL,storage,8,slot!=0};
    assert(stage_index(input)==OTA_INFO);
    return ota_receive(&dev,input,reply) ? 8 : -1;
}

bool stage_power_ok(void) { assert(false); return false; }
bool stage_program(uint32_t off,const uint8_t *p,uint32_t n) {
    (void)off;(void)p;(void)n;assert(false);return false;
}
bool ota_erase(void) { assert(false);return false; }
bool ota_retire(void) { assert(false);return false; }
void ota_schedule_restart(void) { assert(false); }
bool rf_power_ok(void) { assert(false);return false; }
bool rf_program(unsigned off,const uint8_t *data,unsigned length) {
    (void)off;(void)data;(void)length;assert(false);return false;
}
