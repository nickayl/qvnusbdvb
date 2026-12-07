// SPDX-License-Identifier: GPL-2.0-only
/// @file
/// em28xx, si2168 and the Linux USB calls on a simulated EM28178 bridge. One case per argument.

#include "harness.h"

#include "support/check.hpp"
#include "support/chips.hpp"
#include "support/simulated_transport.hpp"
#include "usb/handle.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace std::chrono_literals;
using qvn::testing::check;
using qvn::testing::Chip;
using qvn::testing::Peripheral;
using qvn::testing::SimulatedTransport;

namespace {

const qvn::Log quiet(qvn::LogLevel::error);

constexpr std::uint8_t stream_endpoint = 0x84;
constexpr std::string_view demodulator_firmware = "dvb-demod-si2168-b40-01.fw";

/// The vendor protocol of the bridge: registers, I2C messages and a transport stream.
class Em28178 final : public Peripheral {
public:
    std::atomic<bool> silent = false;
    std::atomic<std::uint32_t> shortfall = 0;
    std::atomic<bool> no_signal = false;

    /// @param address A 7-bit I2C address.
    /// @param chip The chip behind the bridge there, which must outlive the bridge.
    void place(std::uint16_t address, Chip& chip) { _chips.emplace(address, &chip); }

    std::optional<Answer> answer(const qvn_usb_request& request) override
    {
        if (request.type == QVN_USB_CONTROL) {
            return control(request);
        }
        const bool enabled = (_registers[0x5F] & 0x01) != 0;
        const auto now = std::chrono::steady_clock::now();
        // A real bridge delivers at the rate of the multiplex; this keeps the test from spinning.
        if (request.endpoint != stream_endpoint || !enabled || no_signal || now < _next_data) {
            return std::nullopt;
        }
        _next_data = now + 200us;
        if (request.type == QVN_USB_BULK) {
            fill(std::span(request.buffer, request.length));
            return Answer{QVN_USB_OK, request.length};
        }
        std::uint32_t total = 0;
        for (std::uint32_t index = 0; index < request.packet_count; ++index) {
            qvn_usb_iso_packet& packet = request.packets[index];
            fill(std::span(request.buffer + packet.offset, packet.length));
            packet.actual_length = packet.length;
            packet.status = QVN_USB_OK;
            total += packet.length;
        }
        return Answer{QVN_USB_OK, total};
    }

private:
    std::optional<Answer> control(const qvn_usb_request& request)
    {
        if (silent) {
            return std::nullopt;
        }
        const bool to_host = (request.setup[0] & 0x80) != 0;
        const std::uint8_t vendor_request = request.setup[1];
        const std::uint16_t index = static_cast<std::uint16_t>(request.setup[4] | (request.setup[5] << 8));
        const std::span data(request.buffer, request.length);
        if (vendor_request == 0) {
            for (std::size_t offset = 0; offset < data.size(); ++offset) {
                std::uint8_t& reg = _registers[(index + offset) & 0xFF];
                if (to_host) {
                    data[offset] = reg;
                }
                else {
                    reg = data[offset];
                }
            }
        }
        else if (vendor_request == 2 || vendor_request == 3) {
            const auto chip = _chips.find(static_cast<std::uint16_t>(index >> 1));
            // Register 5 holds the outcome of the last I2C message; 0x10 is "not acknowledged".
            _registers[0x05] = chip == _chips.end() ? 0x10 : 0x00;
            if (to_host) {
                std::ranges::fill(data, std::uint8_t{0});
            }
            if (chip != _chips.end() && !data.empty()) {
                if (to_host) {
                    ++chip->second->reads;
                    chip->second->answer(data);
                }
                else {
                    chip->second->receive(data);
                }
            }
        }
        else {
            return Answer{QVN_USB_STALLED, 0};
        }
        return Answer{QVN_USB_OK, request.length - std::min(request.length, shortfall.load())};
    }

    static void fill(std::span<std::uint8_t> buffer)
    {
        for (std::size_t offset = 0; offset < buffer.size(); ++offset) {
            buffer[offset] = offset % 188 == 0 ? 0x47 : static_cast<std::uint8_t>(offset);
        }
    }

    std::array<std::uint8_t, 256> _registers{};
    std::map<std::uint16_t, Chip*> _chips;
    std::chrono::steady_clock::time_point _next_data{};
};

/// A bridge, its transport and the driver code over it.
struct Rig {
    Em28178 bridge;
    std::unique_ptr<SimulatedTransport> transport = std::make_unique<SimulatedTransport>(quiet, bridge);
    qvn_harness* harness;

    explicit Rig(int bulk = 1) : harness(qvn_harness_open(qvn::handle_of(*transport), bulk)) {}
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;
    ~Rig() { qvn_harness_close(harness); }

    [[nodiscard]] qvn_stream_counts counts() const
    {
        qvn_stream_counts counts{};
        qvn_harness_stream_counts(harness, &counts);
        return counts;
    }
};

bool is(int error, std::string_view name)
{
    return qvn_harness_errno(error) == name;
}

bool eventually(const std::function<bool()>& condition)
{
    const auto limit = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > limit) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

void registers()
{
    Rig rig;
    check(qvn_harness_write_register(rig.harness, 0x42, 0xA5) == 1, "a register write of one byte through em28xx");
    check(qvn_harness_read_register(rig.harness, 0x42) == 0xA5, "the value read back");
    std::array<std::uint8_t, 1> data{};
    std::uint32_t actual = 0;
    check(qvn_harness_control_urb(rig.harness, 0x42, data.data(), 1, &actual) == 0 && actual == 1 && data[0] == 0xA5,
          "the same value through a control URB");
}

void control_faults()
{
    Rig rig;
    std::array<std::uint8_t, 4> data{};
    rig.bridge.shortfall = 3;
    check(qvn_harness_control_read(rig.harness, 0, 0, data.data(), 4, 100) == 1, "a short read to answer its length");
    rig.bridge.shortfall = 0;
    check(is(qvn_harness_control_read(rig.harness, 9, 0, data.data(), 4, 100), "EPIPE"), "an unknown request to stall");
    check(qvn_harness_control_read(rig.harness, 0, 0, data.data(), 4, 100) == 4, "the next request to succeed");
    rig.bridge.silent = true;
    const auto started = std::chrono::steady_clock::now();
    check(is(qvn_harness_control_read(rig.harness, 0, 0, data.data(), 4, 60), "ETIMEDOUT"), "silence to time out");
    check(std::chrono::steady_clock::now() - started >= 60ms, "after the time limit");
    // em28xx_read_reg folds every failure it does not name into EIO.
    check(is(qvn_harness_read_register(rig.harness, 0), "EIO"), "em28xx to report a failed register read");
}

void stream(int bulk)
{
    Rig rig(bulk);
    check(qvn_harness_start_stream(rig.harness) == 0, "streaming to start");
    check(eventually([&] { return rig.counts().completions >= 20; }), "twenty completions");
    qvn_harness_stop_stream(rig.harness);
    const qvn_stream_counts stopped = rig.counts();
    std::this_thread::sleep_for(20ms);
    check(rig.counts().completions == stopped.completions, "no completion after the stop");
    check(stopped.bytes > 0 && stopped.misaligned == 0, "transport packets");
    // The URBs still waiting when the stream stopped were killed and are not counted as errors.
    check(stopped.errors == 0, "no error");
}

void bulk_stream() { stream(1); }
void isochronous_stream() { stream(0); }

void silent_stream_stops()
{
    Rig rig;
    rig.bridge.no_signal = true;
    check(qvn_harness_start_stream(rig.harness) == 0, "streaming to start");
    std::this_thread::sleep_for(50ms);
    check(rig.counts().completions == 0, "no data without a signal");
    qvn_harness_stop_stream(rig.harness);
    check(rig.counts().completions == 0, "the stop to return with nothing delivered");
}

void stalled_stream_recovers()
{
    Rig rig;
    check(qvn_harness_start_stream(rig.harness) == 0, "streaming to start");
    check(eventually([&] { return rig.counts().bytes > 0; }), "data");
    rig.transport->stall(stream_endpoint);
    check(eventually([&] { return is(rig.counts().last_error, "EPIPE"); }), "the stall to reach the driver");
    check(qvn_harness_clear_stream_halt(rig.harness) == 0, "the halt to clear");
    const std::uint64_t before = rig.counts().bytes;
    check(eventually([&] { return rig.counts().bytes > before; }), "data again");
    qvn_harness_stop_stream(rig.harness);
}

void removed_while_streaming()
{
    Em28178 bridge;
    auto transport = std::make_unique<SimulatedTransport>(quiet, bridge);
    qvn_harness* harness = qvn_harness_open(qvn::handle_of(*transport), 1);
    const auto counts = [&] {
        qvn_stream_counts value{};
        qvn_harness_stream_counts(harness, &value);
        return value;
    };
    check(qvn_harness_start_stream(harness) == 0, "streaming to start");
    check(eventually([&] { return counts().bytes > 0; }), "data");
    transport->unplug();
    std::this_thread::sleep_for(50ms);
    const qvn_stream_counts gone = counts();
    std::this_thread::sleep_for(50ms);
    check(counts().completions == gone.completions, "em28xx not to resubmit to a device that left");
    // em28xx returns on ESHUTDOWN before counting, so the removal is seen on the next calls.
    check(is(qvn_harness_read_register(harness, 0), "ENODEV"), "register reads to say the device left");
    qvn_harness_stop_stream(harness);
    qvn_harness_close(harness);
    transport.reset();

    // The device that comes back is a new transport and a new device.
    Rig returned;
    check(qvn_harness_start_stream(returned.harness) == 0, "the device that came back to stream");
    check(eventually([&] { return returned.counts().bytes > 0; }), "data from it");
    qvn_harness_stop_stream(returned.harness);
}

/// A folder of firmware, removed with the case.
class FirmwareFolder final {
public:
    FirmwareFolder() : _path(std::filesystem::temp_directory_path() / ("qvnusbdvb-firmware-" + std::to_string(::getpid())))
    {
        std::filesystem::create_directory(_path);
    }
    FirmwareFolder(const FirmwareFolder&) = delete;
    FirmwareFolder& operator=(const FirmwareFolder&) = delete;
    ~FirmwareFolder() { std::filesystem::remove_all(_path); }

    [[nodiscard]] const std::filesystem::path& path() const { return _path; }

    void write(std::span<const std::uint8_t> content) const
    {
        std::ofstream(_path / demodulator_firmware, std::ios::binary)
            .write(reinterpret_cast<const char*>(content.data()), static_cast<std::streamsize>(content.size()));
    }

private:
    std::filesystem::path _path;
};

/// An image in the 17 byte format si2168 recognises: a length, then that many command bytes.
std::vector<std::uint8_t> sound_image()
{
    std::vector<std::uint8_t> image;
    for (int chunk = 0; chunk < 40; ++chunk) {
        image.push_back(16);
        for (int byte = 0; byte < 16; ++byte) {
            image.push_back(static_cast<std::uint8_t>(0x20 + chunk + byte));
        }
    }
    return image;
}

std::uint32_t command_crc(std::span<const std::uint8_t> image)
{
    std::uint32_t crc = 0;
    for (std::size_t offset = 0; offset < image.size(); offset += 17) {
        crc = qvn::testing::crc32(image.subspan(offset + 1, 16), crc);
    }
    return crc;
}

/// Attaches and initialises the chips behind the bridge with a firmware folder in a given state.
void initialise(const std::function<void(const FirmwareFolder&)>& prepare, std::string_view expected, bool boots,
                bool give_folder = true)
{
    const FirmwareFolder folder;
    prepare(folder);
    qvn_kernel_start(give_folder ? folder.path().c_str() : nullptr);
    qvn::testing::FirmwareCheckingDemodulator demodulator(command_crc(sound_image()));
    qvn::testing::ReadyChip tuner({});
    Rig rig;
    rig.bridge.place(qvn::testing::demodulator_address, demodulator);
    rig.bridge.place(qvn::testing::tuner_address, tuner);
    int initialised = 1;
    check(qvn_harness_attach_chips(rig.harness, &initialised) == QVN_ATTACH_COMPLETE, "both chips to attach over the bridge");
    check(is(initialised, expected), std::string("the initialisation to answer ") + std::string(expected) + ", got " + qvn_harness_errno(initialised));
    check(demodulator.booted == boots, "the demodulator to boot only a sound image");
}

void sound_firmware()
{
    initialise([](const FirmwareFolder& folder) { folder.write(sound_image()); }, "0", true);
}

void damaged_firmware()
{
    initialise([](const FirmwareFolder& folder) {
        std::vector<std::uint8_t> image = sound_image();
        image[200] ^= 0x01;
        folder.write(image);
    }, "EIO", false);
}

void missing_firmware()
{
    initialise([](const FirmwareFolder&) {}, "ENOENT", false);
}

void no_firmware_folder()
{
    initialise([](const FirmwareFolder& folder) { folder.write(sound_image()); }, "ENOENT", false, false);
}

void truncated_firmware()
{
    initialise([](const FirmwareFolder& folder) {
        const std::vector<std::uint8_t> image = sound_image();
        folder.write(std::span(image).first(101));
    }, "EINVAL", false);
}

void firmware_that_is_a_folder()
{
    initialise([](const FirmwareFolder& folder) { std::filesystem::create_directory(folder.path() / demodulator_firmware); }, "EINVAL", false);
}

void chips_behind_a_removed_device()
{
    qvn::testing::ReadyChip demodulator(qvn::testing::si2168_b40);
    Rig rig;
    rig.bridge.place(qvn::testing::demodulator_address, demodulator);
    rig.transport->unplug();
    int initialised = 1;
    check(qvn_harness_attach_chips(rig.harness, &initialised) == QVN_ATTACH_NO_DEMODULATOR, "no chip behind a device that left");
    check(demodulator.reads == 0, "nothing to reach it");
}

/// Starts the kernel without firmware before a case that does not name a folder itself.
std::function<void()> started(void (*body)())
{
    return [body] {
        qvn_kernel_start(nullptr);
        body();
    };
}

}  // namespace

int main(int argc, char* argv[])
{
    return qvn::testing::run_case(argc, argv, {
        {"registers", started(registers)},
        {"control_faults", started(control_faults)},
        {"bulk_stream", started(bulk_stream)},
        {"isochronous_stream", started(isochronous_stream)},
        {"silent_stream_stops", started(silent_stream_stops)},
        {"stalled_stream_recovers", started(stalled_stream_recovers)},
        {"removed_while_streaming", started(removed_while_streaming)},
        {"chips_behind_a_removed_device", started(chips_behind_a_removed_device)},
        {"sound_firmware", sound_firmware},
        {"damaged_firmware", damaged_firmware},
        {"missing_firmware", missing_firmware},
        {"no_firmware_folder", no_firmware_folder},
        {"truncated_firmware", truncated_firmware},
        {"firmware_that_is_a_folder", firmware_that_is_a_folder},
    });
}
