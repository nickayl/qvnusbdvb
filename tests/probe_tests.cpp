// SPDX-License-Identifier: GPL-2.0-only
/// @file
/// Runs the unmodified probe code of the hosted drivers against scripted chips. One case per argument.

#include <qvnusbdvb/kernel.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <print>
#include <span>
#include <string_view>

namespace {

/// A device answering on the scripted bus.
class Chip {
public:
    Chip() = default;
    Chip(const Chip&) = delete;
    Chip& operator=(const Chip&) = delete;
    virtual ~Chip() = default;

    /// Fills a read message.
    /// @param data The bytes the driver asked for, zeroed.
    virtual void answer(std::span<std::uint8_t> data) = 0;

    /// The number of read messages answered.
    int reads = 0;
};

/// Acknowledges everything and never says it is clear to send.
class SilentChip final : public Chip {
public:
    void answer(std::span<std::uint8_t>) override {}
};

/// Reports the error bit of the Silicon Labs command protocol.
class FailingChip final : public Chip {
public:
    void answer(std::span<std::uint8_t> data) override { data[0] = 0xC0; }
};

/// Is clear to send and reports a part revision to a long enough read.
class ReadyChip final : public Chip {
public:
    explicit ReadyChip(std::array<std::uint8_t, 4> revision) : _revision(revision) {}

    void answer(std::span<std::uint8_t> data) override
    {
        data[0] = 0x80;
        if (data.size() > _revision.size()) {
            std::ranges::copy(_revision, data.begin() + 1);
        }
    }

private:
    std::array<std::uint8_t, 4> _revision;
};

constexpr std::array<std::uint8_t, 4> si2168_b40{'B', 68, '4', '0'};
constexpr std::array<std::uint8_t, 4> no_such_part{'Z', 99, '9', '9'};
constexpr std::uint16_t demodulator_address = 0x64;
constexpr std::uint16_t tuner_address = 0x60;

/// A bus with a chip at some addresses; every other address is not acknowledged.
class ScriptedBus final {
public:
    /// @param address Where the chip answers.
    /// @param chip The chip, which must outlive the bus.
    void place(std::uint16_t address, Chip& chip) { _chips.emplace(address, &chip); }

    /// @return How far the drivers got on this bus.
    [[nodiscard]] qvn_attach attach()
    {
        const qvn_i2c_bus bus{&ScriptedBus::transfer, this};
        return qvn_attach_solohd_chips(&bus);
    }

private:
    /// Answers one message; an address without a chip is not acknowledged.
    static int transfer(void* context, std::uint16_t address, int read, std::uint8_t* data, std::uint16_t length)
    {
        const auto& chips = static_cast<ScriptedBus*>(context)->_chips;
        const auto chip = chips.find(address);
        if (chip == chips.end()) {
            return -ENXIO;
        }
        if (read != 0 && length != 0) {
            const std::span<std::uint8_t> bytes(data, length);
            std::ranges::fill(bytes, std::uint8_t{0});
            ++chip->second->reads;
            chip->second->answer(bytes);
        }
        return 0;
    }

    std::map<std::uint16_t, Chip*> _chips;
};

/// em28xx lists the identifier of the WinTV-soloHD.
bool claims_solohd()
{
    const char* driver = qvn_usb_driver_for(0x2040, 0x8268);
    return driver != nullptr && std::string_view(driver) == "em28xx";
}

/// No driver claims a device it does not list.
bool ignores_strangers()
{
    // The all zero pair is the shape of the entry that ends a device table.
    return qvn_usb_driver_for(0, 0) == nullptr && qvn_usb_driver_for(0x2040, 0) == nullptr
        && qvn_usb_driver_for(0, 0x8268) == nullptr && qvn_usb_driver_for(0x05ac, 0x8268) == nullptr;
}

/// A demodulator that does not acknowledge is refused.
bool empty_bus()
{
    ScriptedBus bus;
    return bus.attach() == QVN_ATTACH_NO_DEMODULATOR;
}

/// A demodulator that never answers is given up after the driver's timeout.
bool silent_demodulator()
{
    SilentChip demodulator;
    ScriptedBus bus;
    bus.place(demodulator_address, demodulator);
    const auto started = std::chrono::steady_clock::now();
    const qvn_attach reached = bus.attach();
    const auto waited = std::chrono::steady_clock::now() - started;
    // si2168 polls for 140 ms before giving up: a broken shim clock returns at once or never.
    std::println("waited {} ms over {} reads", std::chrono::duration_cast<std::chrono::milliseconds>(waited).count(), demodulator.reads);
    return reached == QVN_ATTACH_NO_DEMODULATOR && demodulator.reads > 1
        && waited >= std::chrono::milliseconds(130) && waited < std::chrono::seconds(5);
}

/// The error bit of the command protocol stops the probe at the first answer.
bool failing_demodulator()
{
    FailingChip demodulator;
    ScriptedBus bus;
    bus.place(demodulator_address, demodulator);
    return bus.attach() == QVN_ATTACH_NO_DEMODULATOR && demodulator.reads == 1;
}

/// A part revision si2168 does not know is refused.
bool unknown_demodulator()
{
    ReadyChip demodulator(no_such_part);
    ScriptedBus bus;
    bus.place(demodulator_address, demodulator);
    return bus.attach() == QVN_ATTACH_NO_DEMODULATOR;
}

/// The demodulator attaches and the absent tuner behind it is refused.
bool demodulator_alone()
{
    ReadyChip demodulator(si2168_b40);
    ScriptedBus bus;
    bus.place(demodulator_address, demodulator);
    return bus.attach() == QVN_ATTACH_NO_TUNER;
}

/// Both chips attach and release, repeatedly.
bool both_chips()
{
    ReadyChip demodulator(si2168_b40);
    ReadyChip tuner({});
    ScriptedBus bus;
    bus.place(demodulator_address, demodulator);
    bus.place(tuner_address, tuner);
    // Attaching again and again shows that a release leaves nothing behind.
    constexpr int rounds = 50;
    for (int round = 0; round < rounds; ++round) {
        if (bus.attach() != QVN_ATTACH_COMPLETE) {
            std::println("round {} did not attach", round);
            return false;
        }
    }
    return tuner.reads == rounds;
}

const std::map<std::string_view, std::function<bool()>> cases{
    {"claims_solohd", claims_solohd},
    {"ignores_strangers", ignores_strangers},
    {"empty_bus", empty_bus},
    {"silent_demodulator", silent_demodulator},
    {"failing_demodulator", failing_demodulator},
    {"unknown_demodulator", unknown_demodulator},
    {"demodulator_alone", demodulator_alone},
    {"both_chips", both_chips},
};

}  // namespace

int main(int argc, char* argv[])
{
    const auto chosen = argc == 2 ? cases.find(argv[1]) : cases.end();
    if (chosen == cases.end()) {
        std::println(stderr, "usage: qvnusbdvb_tests <case>");
        return 2;
    }
    if (qvn_kernel_start("firmware") != 0 || !chosen->second()) {
        std::println(stderr, "failed: {}", argv[1]);
        return 1;
    }
    return 0;
}
