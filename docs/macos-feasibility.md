# Hosting the WinTV-soloHD driver on macOS

The Linux 7.3.8 driver of the Hauppauge WinTV-soloHD (`2040:8268`) compiles with AppleClang without a
change to any of its source files and links, with the userspace kernel shim of webcamd, into one
program. The probe functions of its demodulator and tuner drivers run. No USB device can be bound
yet, and nothing here has touched the hardware.

Measured on 7 December 2026 on an Apple silicon Mac with macOS 27.2.1, Apple clang 21.0.0,
CMake 4.5.1, libusb 1.0.30.

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
build/qvnusbdvb probe
```

The configuration step downloads Linux and webcamd at fixed commits into the build folder.

## The board

Line numbers refer to `drivers/media/usb/em28xx` at Linux `v7.3.8`
(`5c986616994475d0e5f56f22dfddd2fadcd2c07b`).

| Fact | Source |
|---|---|
| `2040:8268`, "Hauppauge Retail WinTV-soloHD Bulk", is handled as the board `EM28178_BOARD_PCTV_292E` | `em28xx-cards.c:3065` |
| USB bridge Empia EM28178, demodulator Si2168, tuner Si2157; I2C bus 1 at 400 kHz | `em28xx-cards.c:2517` |
| Si2168 at address `0x64`, parallel transport stream, inverted spectrum | `em28xx-dvb.c:1305` |
| Si2157 at address `0x60` behind the demodulator, IF port 1 | `em28xx-dvb.c:1305` |
| Bulk or isochronous streaming is chosen at probe time from the endpoint descriptors | `em28xx-cards.c:4040`, `:4290` |
| Bulk streaming uses 5 buffers of 94 packets of 512 bytes | `em28xx.h:180`, `:198` |

## Firmware

The bridge needs none. `si2168` reads the chip revision and then asks for
`dvb-demod-si2168-{a20,a30,b40,d60}-01.fw`, without which it cannot initialise. `si2157` looks for a
file matching its part and ROM revision, and a Si2157 without one runs from its ROM. Which revisions
the soloHD carries is only known from the device.

`linux-firmware` ships none of these files. They are collected in
[LibreELEC/dvb-firmware](https://github.com/LibreELEC/dvb-firmware), which states no licence, so this
repository does not carry them and a product cannot assume it may.

## What is reused

| Project | Commit | Licence | Use here |
|---|---|---|---|
| [Linux](https://github.com/gregkh/linux) | `v7.3.8` | GPL-2.0 | `si2157`, `si2168`, `em28xx` (cards, core, DVB, I2C), `dvb-core`, unchanged |
| [webcamd](https://github.com/hselasky/webcamd) | `5e085e420fe9` (April 2023) | BSD-2-Clause; its I2C core and mux are GPL | threads, completions, work queues, timers, firmware loader, I2C core and mux, ID allocators, module init |
| [dualhd-mac](https://github.com/mattrasband/dualhd-mac) | `3e7862cb19be` | GPL-2.0 | reference only |

webcamd is a FreeBSD daemon. Its USB layer (`linux_usb.c`, about 2,900 lines) is written for
FreeBSD's `libusb20`, and its device nodes (`linux_file.c`) for CUSE. Neither is compiled.

dualhd-mac drives the ATSC WinTV-dualHD (`2040:826d`) on macOS with the register sequences of the
Linux drivers ported to Go, so it hosts no driver and covers neither this board nor DVB. Its author
reports that libusb reaches this family of bridges on macOS without a kernel extension or root.

## What macOS needed

None of this touches a Linux source file. The changes to webcamd are one patch of six files in
[`patches`](../patches); the rest is in [`compat`](../compat).

- webcamd uses FreeBSD linker sets to find module init functions. They are provided over Mach-O
  sections.
- Darwin condition variables cannot wait on the monotonic clock, so timed waits became relative.
- Darwin already defines `uuid_t`.
- Linux moved on since 2023: I2C `probe` and `remove` signatures, the mux call, `dev_uevent`, and
  about thirty small helpers.

Three faults compiled cleanly and would have failed at run time:

- Linux 7.3 writes `auto` for a deduced type, through a macro in a header the shim empties. In gnu11
  the same line declares an `int`.
- The shim's `request_firmware` answered `-EINVAL` for a missing file, while `si2157` tries its other
  file name on `-ENOENT` only.
- webcamd's daemon calls `idr_init_cache`; a new host that does not gets ID allocator nodes of zero
  size. AddressSanitizer found it behind an intermittent crash.

## What runs

`qvnusbdvb probe` starts the shim, registers the drivers, lists the USB devices through libusb and
asks the `em28xx` device table about each. On the test machine no USB device was attached. A claimed
device is reported and refused, since nothing can bind it yet.

The cases attach `si2168` and `si2157` to a scripted I2C bus, with the configuration `em28xx` uses for
this board: no answer, a chip that never becomes ready (given up after 143 ms, for a 140 ms timeout
in the driver), the error bit, an unknown revision, a missing tuner, and fifty attach and release
cycles. A scripted chip says nothing about the real one.

## What is missing

| Piece | State | Way forward |
|---|---|---|
| Device binding | not written | build `usb_device` and `usb_interface` from libusb descriptors and call the `em28xx` probe |
| Control transfers | refused with `-ENOSYS` | `libusb_control_transfer` |
| Bulk and isochronous URBs | refused with `-ENOSYS` | libusb asynchronous transfers and one event thread that runs the completion callbacks |
| Firmware loading, work queues, completions | compiled, never exercised | first tuning with real hardware |
| Camera sensors, analog EEPROM | stubs that log and fail | the soloHD uses neither |
| Device nodes | not compiled | the socket bridge below |

### The bridge that replaces CUSE

This part is a design, with no code yet. The drivers keep their Linux interface: the host calls the
`file_operations` that `dvb-core` registers, as webcamd's `linux_file.c` does for CUSE, so tuning is
`FE_SET_PROPERTY` and `FE_READ_STATUS`, and the stream is a demux filter on PID `0x2000` read from the
DVR device. Outwards it offers a Unix domain socket for control (one JSON object per line: list,
tune, status, stop) and one connection per stream carrying raw transport packets to qvntunerlib.

## What the hardware has to answer first

Plugging the stick into any Linux machine and reading `dmesg` gives the two facts that cannot be
had from the sources: whether `em28xx` chose bulk or isochronous transfer, and which Si2168 and
Si2157 revisions and firmware files it asked for.

## Build notes

On macOS the Linux checkout reports a few netfilter headers as modified, because their names differ
only in case. None of them is compiled.
