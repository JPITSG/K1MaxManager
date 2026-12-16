// SPDX-License-Identifier: GPL-2.0-or-later
#include "timeouts.h"

// A write must follow a recent read on this connection. Hold the snapshot
// for the four replies and reject changes made under a different request.
static struct {
    solar_record initial;
    uint8_t nonce[4];
    uint32_t started;
    uint8_t parts;
    bool active, timers;
} transaction;

// Keep this token across STOP and link changes, but never in EEPROM.
// A cold boot must reconcile the default lighting with the current interval.
static solar_record interval;

void solar_disconnect(void) { memset(&transaction,0,sizeof(transaction)); }

bool solar_receive(const uint8_t packet[20], uint8_t reply[8], uint32_t now, bool writable) {
    unsigned op=stage_index(packet);
    // Normalize only the four reads and save. Clear and automatic RGB
    // are solar-only, and a transaction cannot cross between records.
    bool timers=timeout_index(op);
    if (timers) op=SOLAR_READ+(op-TIMEOUT_READ);
    if (packet[0]!=STAGE_PACKET || !solar_index(op) || packet[1]!=packet[4] ||
        memcmp(packet+8,"K1S1",4)) return false;
    solar_record value;
    memcpy(&value,packet+12,sizeof(value));
    if (op<SOLAR_SAVE && !solar_empty(&value)) return false;
    if (op==SOLAR_SAVE && !(timers ? timeout_valid(&value) : solar_valid(&value))) return false;
    if (op==SOLAR_AUTO && (value.bytes[0]>1 || value.bytes[1]!=SOLAR_INTERVAL)) return false;
    if (op==SOLAR_CLEAR) {
        if (memcmp(packet+12,"CLEAR-K1",8)) return false;
        memset(&value,0,sizeof(value));
    }
    reply[0]=STAGE_ACK;
    reply[1]=SOLAR_STORAGE;
    stage_set_index(reply,0);
    memcpy(reply+4,packet+4,4);
    solar_record current;
    if (!(timers ? timeout_load(&current) : solar_load(&current))) return true;
    if (op==SOLAR_READ) {
        transaction.initial=current;
        transaction.started=now;
        transaction.parts=0;
        transaction.active=true;
        transaction.timers=timers;
        memcpy(transaction.nonce,packet+4,4);
    }
    if (!transaction.active || timers!=transaction.timers ||
        (timers && op==SOLAR_SAVE && transaction.parts!=15) ||
        now-transaction.started>=15000 || memcmp(transaction.nonce,packet+4,4)) {
        reply[1]=SOLAR_CONFLICT;
        return true;
    }
    if ((op==SOLAR_SAVE || op==SOLAR_CLEAR) && !memcmp(&value,&current,sizeof(value))) {
        // An ACK may have been lost. An identical request wears no flash.
        reply[1]=op==SOLAR_SAVE ? SOLAR_SAVED : SOLAR_CLEARED;
        return true;
    }
    if (memcmp(&current,&transaction.initial,sizeof(current))) {
        reply[1]=SOLAR_CONFLICT;
        return true;
    }
    if (op==SOLAR_AUTO) {
        if (transaction.parts!=15 || !solar_valid(&current)) {
            reply[1]=SOLAR_CONFLICT;
            return true;
        }
        bool fresh=memcmp(&interval,&value,sizeof(value))!=0;
        reply[1]=fresh && !writable ? SOLAR_REFUSED : solar_rgb(value.bytes[0],fresh);
        if (reply[1]==SOLAR_HELD || reply[1]==SOLAR_APPLIED) interval=value;
        reply[2]=value.bytes[0];
        reply[3]=SOLAR_INTERVAL;
    } else if (op<SOLAR_SAVE) {
        if (solar_empty(&current)) reply[1]=SOLAR_EMPTY;
        else if (!timers && !solar_valid(&current)) reply[1]=SOLAR_INVALID;
        else {
            unsigned part=op-SOLAR_READ;
            transaction.parts|=1u<<part;
            reply[1]=SOLAR_WORD+part;
            memcpy(reply+2,current.bytes+part*2,2);
        }
    } else if (!writable || (!timers && op==SOLAR_SAVE && !solar_valid(&current) && !solar_empty(&current))) {
        reply[1]=SOLAR_REFUSED;
    } else if (timers) {
        if (timeout_store(&value) && timeout_load(&current) && !memcmp(&current,&value,sizeof(value))) {
            k1_apply_timeouts(&transaction.initial,&value);
            reply[1]=SOLAR_SAVED;
        }
    } else if (solar_store(&value) && solar_load(&current) && !memcmp(&value,&current,sizeof(current))) {
        memset(&interval,0,sizeof(interval));
        reply[1]=op==SOLAR_SAVE ? SOLAR_SAVED : SOLAR_CLEARED;
    }
    return true;
}
