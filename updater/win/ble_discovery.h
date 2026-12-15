// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>

namespace ble {
enum class Issue { Other, Access, Sharing };
struct Failure {
    std::string message;
    Issue issue = Issue::Other;
};

inline void pin_keyboard(std::wstring &identity, const std::wstring &selected) {
    if (!identity.empty() && identity != selected) throw Failure{"Paired keyboard changed during the update."};
    identity = selected;
}

template<class Link> std::string discover(Link &link) {
    auto version = link.identify();
    try {
        link.find_mailbox();
    } catch (const Failure &e) {
        if (e.issue != Issue::Access && e.issue != Issue::Sharing) throw;
        // Only discovery can be replayed. Keep the paired ID, device lock
        // and original startup deadline while releasing the old GATT objects.
        link.log("BLE: " + e.message + ". Reopening the same keyboard once with shared access.");
        link.disconnect();
        link.wait_for_retry();
        if (link.identify() != version) throw Failure{"Radio revision changed during Bluetooth discovery."};
        link.request_access();
        link.open_shared();
        link.find_mailbox();
    }
    link.secure_mailbox();
    return version;
}
} // namespace ble
