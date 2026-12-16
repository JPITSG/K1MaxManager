// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "usb_main.h"
#include "transport.h"
#include "wireless.h"
#include <assert.h>
#include <stdio.h>

static uint32_t now;
static transport_t old;
static wt_state_t state=WT_CONNECTED;
static unsigned usb_releases, radio_releases, flushes, timeouts, clears, reinits, waits;
static bool selected;
static bool flush_success=true;
static host_driver_t *driver;
USBDriver USBD1={USB_ACTIVE};
keymap_config_t keymap_config;
host_driver_t wireless_driver;
static void usb_keyboard(report_keyboard_t *report) {
    assert(get_transport()==old && old==TRANSPORT_USB && report->report_id==REPORT_ID_KEYBOARD);
    assert(!report->mods); for(unsigned i=0;i<sizeof(report->keys);i++) assert(!report->keys[i]);
    usb_releases |= 1;
}
static void usb_nkro(report_nkro_t *report) {
    assert(get_transport()==old && report->report_id==REPORT_ID_NKRO && !report->mods);
    for(unsigned i=0;i<sizeof(report->bits);i++) assert(!report->bits[i]);
    usb_releases |= 2;
}
static void usb_mouse(report_mouse_t *report) {
    assert(get_transport()==old && report->report_id==REPORT_ID_MOUSE);
    assert(!report->buttons && !report->x && !report->y && !report->h && !report->v);
    usb_releases |= 4;
}
static void usb_extra(report_extra_t *report) {
    assert(get_transport()==old && !report->usage);
    assert(report->report_id==REPORT_ID_SYSTEM || report->report_id==REPORT_ID_CONSUMER);
    usb_releases |= report->report_id==REPORT_ID_SYSTEM ? 8 : 16;
}
host_driver_t chibios_driver={.send_keyboard=usb_keyboard,.send_nkro=usb_nkro,.send_mouse=usb_mouse,.send_extra=usb_extra};
static void radio_task(void) {}
wt_func_t wireless_transport={.task=radio_task};
uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
void wait_ms(uint16_t value) { now+=value; }
host_driver_t *host_get_driver(void) { return driver; }
void host_set_driver(host_driver_t *value) {
    if(old==TRANSPORT_USB && USBD1.state==USB_ACTIVE) assert(usb_releases==31);
    if((old & TRANSPORT_WIRELESS) && state==WT_CONNECTED) assert(radio_releases && flushes);
    driver=value;
}
void clear_keyboard(void) { assert(get_transport()==old); ++clears; }
wt_state_t wireless_get_state(void) { return state; }
void wireless_release_all(void) { assert(get_transport()==old && (old & TRANSPORT_WIRELESS)); ++radio_releases; }
bool wireless_flush(uint16_t timeout) { assert(get_transport()==old && radio_releases && timeout==500); ++flushes; return flush_success; }
void wireless_disconnect(void) {}
void wireless_connect_ex(uint8_t host, uint16_t timeout) {}
void indicator_stop(void) {}
void indicator_init(void) {}
void lpm_timer_stop(void) {}
void lpm_timer_reset(void) {}
void k1_rgb_reinitialize_driver(void) { ++reinits; }
void k1_rgb_wait_for_key(void) { ++waits; }
void rgb_matrix_disable_timeout_set(uint32_t timeout) {
    assert(timeout==(get_transport()==TRANSPORT_USB ? RGB_MATRIX_TIMEOUT_INFINITE : K1_DISCONNECTED_RGB_IDLE_MS));
}
void rgb_matrix_disable_time_reset(void) { assert(!"transport change counted as input"); }
void keychron_log(const char *msg) { if(!strcmp(msg,"transport:release timeout")) ++timeouts; }

static void select(transport_t next) {
    old=get_transport(); usb_releases=radio_releases=flushes=timeouts=clears=0;
    unsigned before=reinits, waiting=waits;
    set_transport(next);
    assert(get_transport()==next);
    bool changed=old!=next;
    assert(waits==waiting+changed);
    assert(reinits==before+(unsigned)(changed && selected));
    if(changed) selected=true;
    assert(clears==(unsigned)(changed && old!=TRANSPORT_NONE));
    assert(usb_releases==((changed && old==TRANSPORT_USB && USBD1.state==USB_ACTIVE) ? 31U : 0U));
    assert(radio_releases==(unsigned)(changed && (old & TRANSPORT_WIRELESS) && state==WT_CONNECTED));
    assert(flushes==radio_releases);
    assert(timeouts==(unsigned)(flushes && !flush_success));
}
int main(int argc, char **argv) {
    const transport_t modes[]={TRANSPORT_USB,TRANSPORT_BLUETOOTH,TRANSPORT_P2P4};
    unsigned initial=argc==2 ? argv[1][0]-'0' : 0;
    assert(initial<3);
    select(modes[initial]);
    assert(!reinits && now==(initial ? 101U : 5U)); // No duplicate 100 ms LED wait at boot.
    for(unsigned from=0;from<3;from++) for(unsigned to=0;to<3;to++) {
        select(modes[from]); select(modes[to]);
    }
    select(TRANSPORT_BLUETOOTH); flush_success=false; select(TRANSPORT_USB); flush_success=true;
    state=WT_DISCONNECTED; select(TRANSPORT_P2P4); select(TRANSPORT_USB);
    USBD1.state=USB_STOP; select(TRANSPORT_BLUETOOTH);
    puts("old-transport releases, USB report IDs, all transport directions and bounded failure handling: PASS");
}
