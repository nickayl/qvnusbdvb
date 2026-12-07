/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Attaches the demodulator and the tuner of the WinTV-soloHD on a caller's I2C bus.
 * The addresses and the two configurations are those of em28178_dvb_init_pctv_292e in em28xx-dvb.c,
 * which is static and needs a bound em28xx device.
 */

#include <qvnusbdvb/kernel.h>

#include <media/dvb_frontend.h>
#include <media/dvbdev.h>

#include "si2157.h"
#include "si2168.h"

/* Hands each message of a transfer to the caller's bus and stops at the first refusal. */
static int
qvn_i2c_transfer(struct i2c_adapter *adapter, struct i2c_msg *messages, int count)
{
	const struct qvn_i2c_bus *bus = adapter->algo_data;
	int i;

	for (i = 0; i < count; i++) {
		int error = bus->transfer(bus->context, messages[i].addr, (messages[i].flags & I2C_M_RD) != 0,
		    (uint8_t *)messages[i].buf, messages[i].len);

		if (error < 0)
			return (error);
	}
	return (count);
}

/* The caller's bus carries plain I2C messages only. */
static u32
qvn_i2c_functionality(struct i2c_adapter *adapter)
{
	return (I2C_FUNC_I2C);
}

static const struct i2c_algorithm qvn_i2c_algorithm = {
	.master_xfer = qvn_i2c_transfer,
	.functionality = qvn_i2c_functionality,
};

enum qvn_attach
qvn_attach_solohd_chips(const struct qvn_i2c_bus *bus)
{
	struct i2c_adapter adapter = {
		.algo = &qvn_i2c_algorithm,
		.algo_data = (void *)bus,
		.name = "qvnusbdvb",
	};
	struct i2c_adapter *behind_demodulator = NULL;
	struct dvb_frontend *frontend = NULL;
	struct si2168_config si2168_config = {};
	struct si2157_config si2157_config = {};
	struct i2c_client *demodulator;
	struct i2c_client *tuner;
	enum qvn_attach reached;

	if (i2c_add_adapter(&adapter) != 0)
		return (QVN_ATTACH_NO_BUS);

	si2168_config.i2c_adapter = &behind_demodulator;
	si2168_config.fe = &frontend;
	si2168_config.ts_mode = SI2168_TS_PARALLEL;
	si2168_config.spectral_inversion = true;
	demodulator = dvb_module_probe("si2168", NULL, &adapter, 0x64, &si2168_config);
	if (demodulator == NULL) {
		reached = QVN_ATTACH_NO_DEMODULATOR;
	} else {
		si2157_config.fe = frontend;
		si2157_config.if_port = 1;
		tuner = dvb_module_probe("si2157", NULL, behind_demodulator, 0x60, &si2157_config);
		reached = tuner == NULL ? QVN_ATTACH_NO_TUNER : QVN_ATTACH_COMPLETE;
		dvb_module_release(tuner);
		dvb_module_release(demodulator);
	}
	i2c_del_adapter(&adapter);
	return (reached);
}
