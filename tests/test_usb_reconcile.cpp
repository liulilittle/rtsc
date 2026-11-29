// USB hot-plug reconciliation: the pure diff between a fresh enumerator
// snapshot and the set of device instance ids already announced. The GUI calls
// this every frame while the URBDRC channel is ready; the actions drive
// AddDevice / RemoveDevice on RdpUsbClient.

#include <cstdint>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"
#include "usb_reconcile.h"

namespace {

rtsc::usb::UsbDeviceInfo MakeDevice(const char* id) {
    rtsc::usb::UsbDeviceInfo info;
    info.instance_id = id;
    return info;
}

}  // namespace

RTSC_TEST(usb_reconcile_announces_a_newly_inserted_device) {
    const auto actions = rtsc::gui::UsbReconcile(
        {MakeDevice("USB\\VID_1&PID_1\\NEW")}, {},
        [](const rtsc::usb::UsbDeviceInfo&) { return true; });
    CHECK_EQ(actions.size(), static_cast<size_t>(1));
    if (actions.empty()) return;
    CHECK(!actions[0].remove);
    CHECK(actions[0].instance_id == "USB\\VID_1&PID_1\\NEW");
}

RTSC_TEST(usb_reconcile_keeps_an_already_announced_device_alone) {
    const auto actions = rtsc::gui::UsbReconcile(
        {MakeDevice("USB\\VID_1&PID_1\\SAME")}, {"USB\\VID_1&PID_1\\SAME"},
        [](const rtsc::usb::UsbDeviceInfo&) { return true; });
    CHECK(actions.empty());
}

RTSC_TEST(usb_reconcile_retracts_an_unplugged_device) {
    const auto actions = rtsc::gui::UsbReconcile(
        {}, {"USB\\VID_1&PID_1\\GONE"},
        [](const rtsc::usb::UsbDeviceInfo&) { return true; });
    CHECK_EQ(actions.size(), static_cast<size_t>(1));
    if (actions.empty()) return;
    CHECK(actions[0].remove);
    CHECK(actions[0].instance_id == "USB\\VID_1&PID_1\\GONE");
}

RTSC_TEST(usb_reconcile_mixed_new_and_unplugged) {
    // A is new, B stays, C was unplugged.
    const auto actions = rtsc::gui::UsbReconcile(
        {MakeDevice("A"), MakeDevice("B")}, {"B", "C"},
        [](const rtsc::usb::UsbDeviceInfo&) { return true; });
    CHECK_EQ(actions.size(), static_cast<size_t>(2));
    bool saw_add_a = false;
    bool saw_remove_c = false;
    for (const auto& action : actions) {
        if (!action.remove) {
            saw_add_a = saw_add_a || action.instance_id == "A";
        } else {
            saw_remove_c = saw_remove_c || action.instance_id == "C";
        }
    }
    CHECK(saw_add_a);
    CHECK(saw_remove_c);
}

RTSC_TEST(usb_reconcile_gated_device_is_never_announced) {
    // The gate rejects "DENIED" so it must not be announced even though it is
    // not tracked yet.
    const auto actions = rtsc::gui::UsbReconcile(
        {MakeDevice("OK"), MakeDevice("DENIED")}, {},
        [](const rtsc::usb::UsbDeviceInfo& d) {
            return d.instance_id == "OK";
        });
    CHECK_EQ(actions.size(), static_cast<size_t>(1));
    if (actions.empty()) return;
    CHECK(actions[0].instance_id == "OK");
}

RTSC_TEST(usb_reconcile_does_not_retract_device_still_enumerated) {
    // tracked "DENIED" still present in the snapshot but gated away by the
    // caller map must not produce a spurious retract.
    const auto actions = rtsc::gui::UsbReconcile(
        {MakeDevice("DENIED")}, {"DENIED"},
        [](const rtsc::usb::UsbDeviceInfo&) { return false; });
    CHECK(actions.empty());
}

int main() { return ::rtsc::test::run_all("rtsc_usb_reconcile_tests"); }