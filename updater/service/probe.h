// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "protocol.h"
#include "../core/k1_identity.h"
#include "../../firmware/k1max_ansi_rgb/app/stage.h"
#include <cstring>

namespace lighting {
// Read-only wire constants from app/ota.h. Exercised against the compiled
// keyboard receiver in the device-free protocol test.
constexpr uint16_t version_index = 0xff00;
constexpr uint8_t slot_a = 0x50, slot_b = 0x51;
// The only BLE write in Phase 1 is the read-only OTA_INFO request.
// The echoed nonce must come from the STM32, even when the radio has
// retained an old response. No location or device identifier is recorded.
template<class Link> State probe(Link &link, Report &out, uint32_t nonce) {
    uint8_t pnp[64]{}, model[64]{}, revision[64]{}, answer[64]{};
    out.step = Step::Info;
    int a = link.info(0x2a50, pnp);
    if (a < 0) return State::Transport;
    int b = link.info(0x2a24, model);
    if (b < 0) return State::Transport;
    int c = link.info(0x2a26, revision);
    if (c < 0) return State::Transport;
    if (!k1_matches_device(pnp, a, model, b, revision, c)) return State::Identity;
    if (std::memcmp(revision, "0.3.", 4)) return State::Unsupported;
    out.step = Step::Control;
    if (!link.control()) return State::Transport;
    out.step = Step::Read;
    if (link.read(answer) != 8) return State::Transport;
    if (!std::memcmp(answer+4, &nonce, 4)) nonce ^= 1;
    uint8_t packet[20] = {STAGE_PACKET, (uint8_t)nonce};
    stage_set_index(packet, version_index);
    std::memcpy(packet+4, &nonce, 4);
    std::memcpy(packet+8, "K1-UPDATE-V5", 12);
    for (unsigned attempt=0; attempt<4; ++attempt) {
        out.step = Step::Write;
        if (!link.send(packet)) return State::Transport;
        if (!link.wait(attempt ? 250 : 100)) return State::Offline;
        out.step = Step::Reply;
        int n = link.read(answer);
        if (n < 0) return State::Transport;
        if (n!=8 || answer[0]!=STAGE_ACK || std::memcmp(answer+4, packet+4, 4)) continue;
        if (answer[1]!=slot_a && answer[1]!=slot_b) return State::NoReply;
        uint16_t generation = stage_index(answer);
        if (!generation || generation>9999) return State::NoReply;
        out.generation = generation;
        out.slot = answer[1]==slot_b ? 'B' : 'A';
        std::memcpy(out.radio, revision, 5);
        out.step = Step::None;
        return State::Confirmed;
    }
    return State::NoReply;
}
} // namespace lighting
