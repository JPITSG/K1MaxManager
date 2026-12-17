// SPDX-License-Identifier: MIT
#include "ble_discovery.h"
#include <cassert>
#include <set>

using namespace ble;

// Model only the Windows calls. Returning from discover() lets a command begin.
struct Link {
    std::wstring identity;
    std::string events;
    std::string version = "0.3.2";
    Issue issue = Issue::Access;
    bool changed_device = false, changed_revision = false;
    bool connected = true;
    int attempts = 0;
    std::set<std::string> failures;
    void event(const std::string &name) {
        if (!events.empty()) events += " ";
        events += name;
        if (failures.count(name))
            throw Failure{"Windows error", issue};
    }
    bool open_paired() {
        ++attempts;
        pin_keyboard(identity, attempts > 1 && changed_device ? L"second" : L"first");
        return connected;
    }
    bool may_connect() const { return true; } // Explicit updates may wake the device.
    std::string identify(bool online) {
        event(online ? "identify" : "connect");
        return attempts > 1 && changed_revision ? "0.3.1" : version;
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

static void check_versions() {
    VersionScan scan;
    assert(scan.take(0,0));
    for (int tick=0; tick<60; ++tick) assert(!scan.take(0,0));
    scan.pending=true; // Rescan
    assert(scan.take(0,0));
    for (auto devices : {std::pair{1,0}, std::pair{0,1}, std::pair{2,0}, std::pair{0,2}}) {
        VersionScan wired;
        assert(!wired.take(devices.first,devices.second));
        assert(!wired.take(0,0));
    }

    for (auto revision : {"0.3.0","0.3.1","0.3.2","0.2.9","0.2.2"}) {
        Link link;
        link.version=revision;
        std::string radio;
        assert(discover(link,&radio)==revision && radio==revision);
        assert(link.events==(revision[2]=='3' ? "identify find secure" : "identify"));
    }
    Link offline;
    std::string radio;
    offline.connected=false;
    check(offline, {}, "connect find secure", true);
    try { discover(offline,&radio); assert(false); }
    catch (const Failure &) {}
    assert(offline.events.empty() && radio.empty());

    Link link;
    link.failures={"find"};
    assert(discover(link,&radio)=="0.3.2" && radio=="0.3.2");
    assert(link.events=="identify find close wait identify share retry secure");
    for (auto failure : {"identify","secure","retry","changed"}) {
        Link failed;
        failed.failures={"find",failure};
        failed.changed_revision=std::string(failure)=="changed";
        radio.clear();
        try { discover(failed,&radio); assert(false); }
        catch (const Failure &) {}
        assert(radio==(failed.changed_revision || failed.events=="identify" ? "" : "0.3.2"));
    }
}

int main() {
    check_versions();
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
    check(link, {"find"}, "identify find close wait");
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
