// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <utility>

namespace ble {
struct VersionScan {
    bool pending = true;
    bool take(int keyboards, int bootloaders) {
        // Consume even when USB wins, so unplugging cannot start a scan.
        return std::exchange(pending, false) && !keyboards && !bootloaders;
    }
};

enum class Issue { Other, Access, Sharing };
struct Failure {
    std::string message;
    Issue issue = Issue::Other;
};

inline void pin_keyboard(std::wstring &identity, const std::wstring &selected) {
    if (!identity.empty() && identity != selected) throw Failure{"Paired keyboard changed during the update."};
    identity = selected;
}

inline bool supports_info(const std::string &version) {
    return version == "0.3.0" || version == "0.3.1" || version == "0.3.2";
}

// A version check can report the validated radio even if the keyboard
// protocol is unavailable. Older radios cannot forward OTA_INFO.
template<class Link> std::string discover(Link &link, std::string *radio = nullptr) {
    auto identify = [&]() {
        bool connected = link.open_paired();
        // Uncached service discovery can itself initiate a connection.
        if (!connected && (radio || !link.may_connect()))
            throw Failure{"K1 Max is paired but offline. Select this PC's BT slot and wake the keyboard."};
        return link.identify(connected);
    };
    auto version = identify();
    if (radio) {
        *radio = version;
        if (!supports_info(version)) return version;
    }
    try {
        link.find_mailbox();
    } catch (const Failure &e) {
        if (e.issue != Issue::Access && e.issue != Issue::Sharing) throw;
        // Only discovery can be replayed. Keep the paired ID, device lock
        // and original startup deadline while releasing the old GATT objects.
        link.log("BLE: " + e.message + ". Reopening the same keyboard once with shared access.");
        link.disconnect();
        if (radio) radio->clear();
        link.wait_for_retry();
        if (identify() != version) throw Failure{"Radio revision changed during Bluetooth discovery."};
        if (radio) *radio = version;
        else link.request_access(); // No explicit permission prompt during a background check.
        link.open_shared();
        link.find_mailbox();
    }
    link.secure_mailbox();
    return version;
}
} // namespace ble
