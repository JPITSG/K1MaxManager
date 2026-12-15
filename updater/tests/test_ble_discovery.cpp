// SPDX-License-Identifier: GPL-2.0-or-later
#include "ble_discovery.h"
#include <cassert>
#include <set>

using namespace ble;

// Model only the Windows calls. Returning from discover() lets a command begin.
struct Link {
    std::wstring identity;
    std::string events;
    Issue issue = Issue::Access;
    bool changed_device = false, changed_revision = false;
    int attempts = 0;
    std::set<std::string> failures;
    void event(const std::string &name) {
        if (!events.empty()) events += " ";
        events += name;
        if (failures.count(name))
            throw Failure{"Windows error", issue};
    }
    std::string identify() {
        ++attempts;
        event("identify");
        pin_keyboard(identity, attempts > 1 && changed_device ? L"second" : L"first");
        return attempts > 1 && changed_revision ? "0.3.1" : "0.3.2";
    }
    void find_mailbox() { event(attempts == 1 ? "find" : "retry"); }
    void disconnect() { event("close"); }
    void wait_for_retry() { event("wait"); }
    void request_access() { event("permission"); }
    void open_shared() { event("share"); }
    void secure_mailbox() { event("secure"); }
    void log(const std::string &) {}
};

static void check(Link link, const std::set<std::string> &failures, const char *events, bool success = false) {
    link.failures = failures;
    bool ready = false;
    try {
        auto revision = discover(link);
        assert(revision == "0.3.2");
        ready = true;
    } catch (const Failure &) {}
    assert(ready == success);
    assert(link.events == events);
}

int main() {
    Link link;
    check(link, {}, "identify find secure", true);
    // Verified identity, access denied discovering the control value.
    check(link, {"find"}, "identify find close wait identify permission share retry secure", true);
    link.issue = Issue::Sharing;
    check(link, {"find"}, "identify find close wait identify permission share retry secure", true);
    link.issue = Issue::Other;
    check(link, {"find"}, "identify find"); // Duplicate or missing UUID.
    link.issue = Issue::Access;
    link.changed_device = true;
    check(link, {"find"}, "identify find close wait identify");
    link.changed_device = false;
    link.changed_revision = true;
    check(link, {"find"}, "identify find close wait identify");
    link.changed_revision = false;
    check(link, {"identify"}, "identify");
    check(link, {"secure"}, "identify find secure");
    check(link, {"find", "wait"}, "identify find close wait"); // Pause or expired deadline.
    check(link, {"find", "permission"}, "identify find close wait identify permission");
    check(link, {"find", "share"}, "identify find close wait identify permission share");
    check(link, {"find", "retry"}, "identify find close wait identify permission share retry");
}
