# qvnusbdvb

Userspace host for Linux DVB USB tuner drivers, developed by [Quven](https://quven.tv). It runs the drivers outside the kernel over libusb, starting with macOS, and hands the transport stream to [qvntunerlib](https://github.com/nickayl/qvntunerlib) over a local socket.

The project is young: the driver of one stick runs against a simulated device and has not been tried on hardware. What builds and runs today and what is missing are in [the macOS notes](docs/macos-feasibility.md); a client reads [the bridge protocol](docs/bridge-protocol.md).

## Licence

GPL-2.0-only, because the drivers come from the Linux kernel. See `LICENSE`.
