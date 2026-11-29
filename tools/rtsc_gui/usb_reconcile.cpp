#include "usb_reconcile.h"

#include <algorithm>

namespace rtsc::gui {

std::vector<UsbReconcileAction> UsbReconcile(
    const std::vector<rtsc::usb::UsbDeviceInfo>& enumerated,
    const std::vector<std::string>& tracked_ids,
    const std::function<bool(const rtsc::usb::UsbDeviceInfo&)>& allows) {
    std::vector<UsbReconcileAction> actions;

    // Announce a device that is present now and was not announced before.
    for (const auto& device : enumerated) {
        if (!allows(device)) {
            continue;
        }
        if (std::find(tracked_ids.begin(), tracked_ids.end(),
                      device.instance_id) != tracked_ids.end()) {
            continue;
        }
        UsbReconcileAction action;
        action.instance_id = device.instance_id;
        action.info = device;
        actions.push_back(std::move(action));
    }

    // Retract a device that was announced but is no longer present in the
    // physical snapshot (unplugged).
    for (const auto& id : tracked_ids) {
        const bool present = std::any_of(
            enumerated.begin(), enumerated.end(),
            [&id](const rtsc::usb::UsbDeviceInfo& d) {
                return d.instance_id == id;
            });
        if (present) {
            continue;
        }
        UsbReconcileAction action;
        action.remove = true;
        action.instance_id = id;
        actions.push_back(std::move(action));
    }

    return actions;
}

}  // namespace rtsc::gui
