// SPDX-License-Identifier: GPL-2.0-only
/// @file
/// `qvnusbdvb probe` starts the hosted drivers and says which attached devices they claim.
/// `--firmware` names the folder the drivers read firmware from; nothing is read from anywhere else.
/// Exit status 0 when no device is claimed, 3 when one is claimed and cannot be bound yet, 2 on a refused
/// command line or a USB failure.

#include "log.hpp"
#include "usb_bus.hpp"

#include <qvnusbdvb/kernel.h>

#include <cstdio>
#include <filesystem>
#include <optional>
#include <print>
#include <span>
#include <string_view>

namespace {

/// What the command line asks for.
struct Options {
    qvn::LogLevel threshold = qvn::LogLevel::warn;
    const char* firmware = nullptr;
};

/// @return The options of an accepted command line, or nothing.
std::optional<Options> parse(std::span<char* const> arguments)
{
    if (arguments.size() < 2 || std::string_view(arguments[1]) != "probe" || arguments.size() % 2 != 0) {
        return std::nullopt;
    }
    Options options;
    for (std::size_t index = 2; index < arguments.size(); index += 2) {
        const std::string_view name = arguments[index];
        if (name == "--log") {
            const auto level = qvn::Log::parse(arguments[index + 1]);
            if (!level) {
                return std::nullopt;
            }
            options.threshold = *level;
        }
        else if (name == "--firmware" && std::filesystem::is_directory(arguments[index + 1])) {
            options.firmware = arguments[index + 1];
        }
        else {
            return std::nullopt;
        }
    }
    return options;
}

}  // namespace

int main(int argc, char* argv[])
{
    const auto options = parse(std::span<char* const>(argv, static_cast<std::size_t>(argc)));
    if (!options) {
        std::println(stderr, "usage: qvnusbdvb probe [--firmware <existing folder>] [--log trace|debug|info|warn|error]");
        return 2;
    }

    const qvn::Log log(options->threshold);
    qvn_kernel_start(options->firmware);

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
