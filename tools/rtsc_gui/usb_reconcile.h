#pragma once

#include <functional>
#include <string>
#include <vector>

#include "rtsc/usb/usb_device.h"

namespace rtsc::gui {

// One reconciliation action for USB hot-plug support: announce a newly
// inserted device (remove == false) or retract one that was physically
// unplugged (remove == true). `info` is only valid when `remove` is false.
struct UsbReconcileAction {
    bool remove = false;
    std::string instance_id;
    rtsc::usb::UsbDeviceInfo info;
};

// Computes the diff between a fresh enumerator snapshot and the set of device
// instance ids that have already been announced to the server. `allows` is the
// gate that decides whether a device may be shared at all (RTSC_REDIRECT_USB /
// camera-only determination lives in the caller). Pure: no I/O, no ownership.
std::vector<UsbReconcileAction> UsbReconcile(
    const std::vector<rtsc::usb::UsbDeviceInfo>& enumerated,
    const std::vector<std::string>& tracked_ids,
    const std::function<bool(const rtsc::usb::UsbDeviceInfo&)>& allows);

}  // namespace rtsc::gui