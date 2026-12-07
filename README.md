# qvnusbdvb

Userspace host for Linux DVB USB tuner drivers, developed by [Quven](https://quven.tv). It runs the drivers outside the kernel over libusb, starting with macOS, and hands the transport stream to [qvntunerlib](https://github.com/nickayl/qvntunerlib) over a local socket.

The project has just started and cannot drive a tuner yet. What builds and runs today, and what is missing, is in [the macOS feasibility notes](docs/macos-feasibility.md).

## Licence

GPL-2.0-only, because the drivers come from the Linux kernel. See `LICENSE`.
