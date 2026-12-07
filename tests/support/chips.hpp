// SPDX-License-Identifier: GPL-2.0-only
/// @file
/// Scripted Silicon Labs chips: what they answer on I2C. They say nothing about the real parts.

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace qvn::testing {

/// A device answering on a scripted bus.
class Chip {
public:
    Chip() = default;
    Chip(const Chip&) = delete;
    Chip& operator=(const Chip&) = delete;
    virtual ~Chip() = default;

    /// Takes a write message.
    /// @param data The bytes the driver sent.
    virtual void receive(std::span<const std::uint8_t> data) = 0;

    /// Fills a read message.
    /// @param data The bytes the driver asked for, zeroed.
    virtual void answer(std::span<std::uint8_t> data) = 0;

    /// The number of read messages answered.
    int reads = 0;
};

/// Acknowledges everything and never says it is clear to send.
class SilentChip final : public Chip {
public:
    void receive(std::span<const std::uint8_t>) override {}
    void answer(std::span<std::uint8_t>) override {}
};

/// Reports the error bit of the Silicon Labs command protocol.
class FailingChip final : public Chip {
public:
    void receive(std::span<const std::uint8_t>) override {}
    void answer(std::span<std::uint8_t> data) override { data[0] = 0xC0; }
};

/// A part revision as the revision query returns it.
using Revision = std::array<std::uint8_t, 4>;

inline constexpr Revision si2168_b40{'B', 68, '4', '0'};
inline constexpr Revision no_such_part{'Z', 99, '9', '9'};
inline constexpr std::uint16_t demodulator_address = 0x64;
inline constexpr std::uint16_t tuner_address = 0x60;

/// Is clear to send and reports a part revision to a long enough read.
class ReadyChip final : public Chip {
public:
    explicit ReadyChip(Revision revision) : _revision(revision) {}

    void receive(std::span<const std::uint8_t>) override {}

    void answer(std::span<std::uint8_t> data) override
    {
        data[0] = 0x80;
        if (data.size() > _revision.size()) {
            std::ranges::copy(_revision, data.begin() + 1);
        }
    }

private:
    Revision _revision;
};

/// @return The CRC-32 of the bytes, continuing from an earlier result.
inline std::uint32_t crc32(std::span<const std::uint8_t> data, std::uint32_t crc = 0)
{
    crc = ~crc;
    for (const std::uint8_t byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

/// A demodulator that takes a firmware download and refuses to boot an image whose CRC is not the
/// expected one. How the real chip reacts to a damaged image is not known.
class FirmwareCheckingDemodulator final : public Chip {
public:
    /// @param expected_crc The CRC of the command bytes of a sound image.
    explicit FirmwareCheckingDemodulator(std::uint32_t expected_crc) : _expected(expected_crc) {}

    void receive(std::span<const std::uint8_t> data) override
    {
        constexpr std::array<std::uint8_t, 3> power_up{0xC0, 0x06, 0x01};
        constexpr std::array<std::uint8_t, 2> boot{0x01, 0x01};
        if (data.size() >= power_up.size() && std::ranges::equal(data.first(power_up.size()), power_up)) {
            _downloading = true;
            _crc = 0;
            _refused = false;
        }
        else if (std::ranges::equal(data, boot)) {
            _refused = _downloading && _crc != _expected;
            booted = _downloading && !_refused;
            _downloading = false;
        }
        else if (_downloading) {
            _crc = crc32(data, _crc);
        }
    }

    void answer(std::span<std::uint8_t> data) override
    {
        data[0] = _refused ? 0xC0 : 0x80;
        if (data.size() > si2168_b40.size()) {
            std::ranges::copy(si2168_b40, data.begin() + 1);
        }
        // The firmware version query answers two ASCII digits among its ten bytes.
        if (data.size() == 10) {
            std::ranges::copy(std::array<std::uint8_t, 4>{'4', '0', 2, 2}, data.begin() + 6);
        }
    }

    /// Whether the last boot command was accepted.
    bool booted = false;

private:
    std::uint32_t _expected;
    std::uint32_t _crc = 0;
    bool _downloading = false;
    bool _refused = false;
};

}  // namespace qvn::testing
