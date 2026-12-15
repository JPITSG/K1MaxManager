// Device-less receiver for the service check. No operation may enter an
// update, change lighting, or write a byte of flash.
#include "radio_install.h"
#include "solar.h"
#include <assert.h>

static solar_record record;
void service_seed(const solar_record *value) { record=*value; }
bool solar_load(solar_record *value) { *value=record; return true; }
bool solar_store(const solar_record *value) { (void)value; assert(false); return false; }

int service_reply(const uint8_t input[20],uint8_t reply[8],unsigned slot) {
    static const k1_boot_policy policy={.tag="K1BOOT4",.version=5};
    static uint8_t storage[1024];
    storage[K1_CONFIRM]=slot==2 ? 255 : 0;
    ota_device dev={&policy,NULL,NULL,storage,slot==3 ? 9 : 8,slot!=0};
    if (solar_index(stage_index(input))) {
        assert(slot==3 && stage_index(input)<SOLAR_SAVE);
        return solar_receive(input,reply,1,false) ? 8 : -1;
    }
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
