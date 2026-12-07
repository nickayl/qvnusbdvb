/* SPDX-License-Identifier: GPL-2.0-only */
/**
 * @file
 * The C boundary of the hosted Linux drivers. Nothing here exposes a kernel type, so C++ can include it.
 */

#ifndef QVNUSBDVB_KERNEL_H
#define QVNUSBDVB_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Starts the shim's threads and runs the init function of every linked module.
 * A second call does nothing.
 *
 * @param firmware_directory Where the drivers' firmware files are looked up.
 * @return 0, or -1 when the directory name is too long for the shim.
 */
int qvn_kernel_start(const char *firmware_directory);

/**
 * Names the hosted USB driver whose device table lists an identifier.
 *
 * @param vendor The USB vendor identifier.
 * @param product The USB product identifier.
 * @return The driver name, or NULL when no registered driver claims the device.
 */
const char *qvn_usb_driver_for(uint16_t vendor, uint16_t product);

/** An I2C bus supplied by the caller. */
struct qvn_i2c_bus {
	/**
	 * Carries out one message.
	 *
	 * @param context The context of the bus.
	 * @param address The 7-bit address.
	 * @param read Non-zero to fill data from the device, zero to send data to it.
	 * @param data The bytes of the message.
	 * @param length The number of bytes.
	 * @return 0, or a negative errno value when the message is not acknowledged.
	 */
	int (*transfer)(void *context, uint16_t address, int read, uint8_t *data, uint16_t length);

	/** Passed back to transfer. */
	void *context;
};

/** How far attaching the chips of the WinTV-soloHD got. */
enum qvn_attach {
	/** The bus could not be registered. */
	QVN_ATTACH_NO_BUS,
	/** si2168 refused the demodulator. */
	QVN_ATTACH_NO_DEMODULATOR,
	/** si2168 attached and si2157 refused the tuner. */
	QVN_ATTACH_NO_TUNER,
	/** Both drivers attached. */
	QVN_ATTACH_COMPLETE,
};

/**
 * Runs the probe functions of si2168 and si2157 as em28xx-dvb.c does for this board, then releases both.
 * qvn_kernel_start must have run.
 *
 * @param bus The bus the demodulator sits on; the tuner is reached through the demodulator.
 * @return How far the attachment got.
 */
enum qvn_attach qvn_attach_solohd_chips(const struct qvn_i2c_bus *bus);

#ifdef __cplusplus
}
#endif

#endif
