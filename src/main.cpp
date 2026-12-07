// SPDX-License-Identifier: GPL-2.0-only
/// @file
/// `qvnusbdvb probe` starts the hosted drivers and says which attached devices they claim.
/// Exit status 0 when none is claimed, 3 when one is claimed and cannot be bound yet, 2 on a refused
/// command line or a USB failure.

#include "log.hpp"
#include "usb_bus.hpp"

#include <qvnusbdvb/kernel.h>

#include <cstdio>
#include <print>
#include <string_view>

int main(int argc, char* argv[])
{
    qvn::LogLevel threshold = qvn::LogLevel::warn;
    const bool probe = argc >= 2 && std::string_view(argv[1]) == "probe";
    bool accepted = probe && argc == 2;
    if (probe && argc == 4 && std::string_view(argv[2]) == "--log") {
        const auto level = qvn::Log::parse(argv[3]);
        accepted = level.has_value();
        threshold = level.value_or(threshold);
    }
    if (!accepted) {
        std::println(stderr, "usage: qvnusbdvb probe [--log trace|debug|info|warn|error]");
        return 2;
    }

    const qvn::Log log(threshold);
    if (qvn_kernel_start("firmware") != 0) {
        log.write(qvn::LogLevel::error, "the hosted drivers did not start");
        return 2;
    }

    const auto bus = qvn::UsbBus::open(log);
    if (!bus) {
        log.write(qvn::LogLevel::error, "libusb did not start: {}", bus.error());
        return 2;
    }
    const auto devices = bus->devices();
    if (!devices) {
        log.write(qvn::LogLevel::error, "the USB devices cannot be listed: {}", devices.error());
        return 2;
    }

    int claimed = 0;
    for (const qvn::UsbDevice& device : *devices) {
        if (const char* driver = qvn_usb_driver_for(device.vendor, device.product)) {
            ++claimed;
            std::println("{:04x}:{:04x} is claimed by {}", device.vendor, device.product, driver);
        }
    }
    std::println("{} USB device(s) seen, {} claimed", devices->size(), claimed);
    if (claimed != 0) {
        log.write(qvn::LogLevel::error, "binding a device to its driver is not implemented");
        return 3;
    }
    return 0;
}
