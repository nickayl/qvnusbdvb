# Hosting the WinTV-soloHD driver on macOS

The Linux 7.3.8 driver of the Hauppauge WinTV-soloHD (`2040:8268`) compiles with AppleClang without a
change to any of its source files and links, with the userspace kernel shim of webcamd, into one
program. Its USB calls run over a transport with two implementations, libusb and a simulated device,
and on the simulated one the register, I2C and streaming code of `em28xx` works end to end. A real
device cannot be bound to the driver yet, and nothing here has touched the hardware.

Measured on 7 December 2026 on an Apple silicon Mac with macOS 27.2.1, Apple clang 21.0.0,
CMake 4.5.1, libusb 1.0.30.

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
build/qvnusbdvb probe
```

`-DQVN_SANITIZE=address,undefined` or `thread` builds with sanitizers; the thread sanitizer leaves the
drivers out. CI runs the portable part on Linux under both, and the whole project on macOS under the
first.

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

qvnusbdvb reads firmware from the folder the user names (`--firmware`) and nowhere else. It downloads
nothing and carries no firmware. A missing file answers `-ENOENT`, which lets `si2157` try its other
name, and a file that cannot be used answers `-EINVAL`, which does not.

`linux-firmware` ships none of these files. They are collected in
[LibreELEC/dvb-firmware](https://github.com/LibreELEC/dvb-firmware), which states no licence, so this
repository does not carry them and a product cannot assume it may.

## What is reused

| Project | Commit | Licence | Use here |
|---|---|---|---|
| [Linux](https://github.com/gregkh/linux) | `v7.3.8` | GPL-2.0 | `si2157`, `si2168`, `em28xx` (cards, core, DVB, I2C), `dvb-core`, unchanged |
| [webcamd](https://github.com/hselasky/webcamd) | `5e085e420fe9` (April 2023) | BSD-2-Clause; its I2C core and mux are GPL | threads, completions, work queues, timers, I2C core and mux, ID allocators, module init |
| [dualhd-mac](https://github.com/mattrasband/dualhd-mac) | `3e7862cb19be` | GPL-2.0 | reference only |

webcamd is a FreeBSD daemon. Its USB layer (`linux_usb.c`, about 2,900 lines) is written for
FreeBSD's `libusb20`, and its device nodes (`linux_file.c`) for CUSE. Neither is compiled.

dualhd-mac drives the ATSC WinTV-dualHD (`2040:826d`) on macOS with the register sequences of the
Linux drivers ported to Go, so it hosts no driver and covers neither this board nor DVB. Its author
reports that libusb reaches this family of bridges on macOS without a kernel extension or root.

## What macOS needed

None of this touches a Linux source file. The changes to webcamd are one patch of five files in
[`patches`](../patches); the rest is in [`compat`](../compat).

- webcamd uses FreeBSD linker sets to find module init functions. They are provided over Mach-O
  sections.
- Darwin condition variables cannot wait on the monotonic clock, so timed waits became relative.
- Darwin already defines `uuid_t`.
- Linux is built without strict aliasing and strict overflow assumptions, and so are the drivers here.
- Linux moved on since 2023: I2C `probe` and `remove` signatures, the mux call, `dev_uevent`, and
  about thirty small helpers.

Three faults compiled cleanly and would have failed at run time:

- Linux 7.3 writes `auto` for a deduced type, through a macro in a header the shim empties. In gnu11
  the same line declares an `int`.
- webcamd's firmware loader answered `-EINVAL` for a missing file, while `si2157` tries its other
  file name on `-ENOENT` only. It has been replaced by the loader described above.
- webcamd's daemon calls `idr_init_cache`; a new host that does not gets ID allocator nodes of zero
  size. AddressSanitizer found it behind an intermittent crash.

## The USB transport

`src/usb/transport.hpp` is the role of an open device, with `LibusbTransport` over the asynchronous
interface of libusb and a `SimulatedTransport` used by the tests. The rules Linux drivers rely on live
in the common part:

- completions run one at a time on a thread of their own, never inside the call that submitted;
- `usb_kill_urb` returns once the completion has run, and refuses resubmission meanwhile;
- a call that would wait, made from a completion, is refused instead of deadlocking;
- a removed device ends what is under way with `-ESHUTDOWN` and answers `-ENODEV` afterwards, and a
  device that comes back is a new transport.

| Linux call | Carried as |
|---|---|
| `usb_control_msg`, `usb_set_interface`, `usb_clear_halt` | synchronous, with the interface's errno values |
| `usb_submit_urb`, `usb_kill_urb` for control, bulk and isochronous URBs | libusb asynchronous transfers and one event thread |
| interrupt URBs | refused with `-ENOSYS`; the DVB path submits none |

Isochronous packets must be contiguous in the buffer, as `em28xx` lays them out.

## What runs

`qvnusbdvb probe` starts the shim, registers the drivers, lists the USB devices through libusb and
asks the `em28xx` device table about each. On the test machine no USB device was attached. A claimed
device is reported and refused, since nothing can bind it yet.

| Cases | What they run | Conditions covered |
|---|---|---|
| 16 transport | the common rules on the simulated device, and libusb refusing an absent one | short reads, silence and time limits, endpoint stall, kill against resubmission, removal and return |
| 4 firmware | the firmware folder | names with folders, empty, oversized and absent files |
| 8 chip probe | `si2168` and `si2157` on a scripted I2C bus | no answer, never ready (given up after 143 ms for a 140 ms timeout), error bit, unknown revision, missing tuner |
| 14 bridge | `em28xx`, `si2168` and the Linux USB calls on a simulated EM28178 | register and control URB access, bulk and isochronous streaming, stall, removal mid-stream, firmware sound, damaged, missing, truncated |

The simulated bridge speaks the vendor protocol `em28xx` uses (registers, I2C messages through
requests 2 and 3, a transport stream on endpoint `0x84`). The simulated demodulator refuses a firmware
image whose CRC is wrong; how the real chip reacts to one is not known. A simulation shows that the
host code behaves, and nothing about the real device.

## What is missing

| Piece | State | Way forward |
|---|---|---|
| Device binding | not written | build the interfaces and endpoints from libusb descriptors and call the `em28xx` probe |
| `LibusbTransport` | compiled, never run against a device | first run with hardware, isochronous transfers and removal included |
| Work queues, frontend thread, demux | compiled, never exercised | first tuning |
| Camera sensors, analog EEPROM | stubs that log and fail | the soloHD uses neither |
| Device nodes | not compiled | the socket bridge below |

### The bridge that replaces CUSE

This part is a design, with no code yet. Decisions are taken in the server processes (qvnusbdvb,
qvntuner and the Quven server); clients only present what they are told. The drivers keep their Linux
interface: the host calls the `file_operations` that `dvb-core` registers, as webcamd's `linux_file.c`
does for CUSE, so tuning is `FE_SET_PROPERTY` and `FE_READ_STATUS`, and the stream is a demux filter on
PID `0x2000` read from the DVR device. Outwards it offers a Unix domain socket for control (one JSON
object per line: list, tune, status, stop) and one connection per stream carrying raw transport packets
to qvntunerlib.

## What the hardware has to answer first

Plugging the stick into any Linux machine and reading `dmesg` gives the two facts that cannot be
had from the sources: whether `em28xx` chose bulk or isochronous transfer, and which Si2168 and
Si2157 revisions and firmware files it asked for.

## Build notes

On macOS the Linux checkout reports a few netfilter headers as modified, because their names differ
only in case. None of them is compiled.
