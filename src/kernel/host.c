/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What webcamd's daemon and its CUSE file layer gave the shim, for a host that has neither,
 * and the two em28xx services that are not built.
 */

#include <qvnusbdvb/kernel.h>

#include <linux/idr.h>
#include <media/tveeprom.h>

#include "em28xx.h"

unsigned long PAGE_SIZE;
unsigned long PAGE_MASK;
unsigned char PAGE_SHIFT;
char global_fw_prefix[128];

int
qvn_kernel_start(const char *firmware_directory)
{
	static int started;

	if (started)
		return (0);
	if (strlcpy(global_fw_prefix, firmware_directory, sizeof(global_fw_prefix)) >= sizeof(global_fw_prefix))
		return (-1);
	PAGE_SIZE = getpagesize();
	PAGE_MASK = ~(PAGE_SIZE - 1);
	for (PAGE_SHIFT = 0; (1UL << PAGE_SHIFT) != PAGE_SIZE; PAGE_SHIFT++)
		;
	/* The order of webcamd's main: without the cache, the ID allocator gets one byte per node. */
	thread_init();
	idr_init_cache();
	linux_parm();
	linux_init();
	linux_late();
	started = 1;
	return (0);
}

/* Drivers and callers share one address space. */
unsigned long
copy_from_user(void *to, const void *from, unsigned long n)
{
	memcpy(to, from, n);
	return (0);
}

unsigned long
copy_to_user(void *to, const void *from, unsigned long n)
{
	memcpy(to, from, n);
	return (0);
}

void *
malloc_vm(size_t size)
{
	return (malloc(size));
}

void
free_vm(void *ptr)
{
	free(ptr);
}

int
check_signal(void)
{
	return (thread_got_stopping() == 0);
}

/* There is no device node to poll. */
void
poll_wakeup_internal(void)
{
}

int
em28xx_detect_sensor(struct em28xx *dev)
{
	printk(KERN_ERR "qvnusbdvb: camera sensors are not built\n");
	return (-ENODEV);
}

void
tveeprom_hauppauge_analog(struct tveeprom *tvee, unsigned char *eeprom_data)
{
	printk(KERN_ERR "qvnusbdvb: the Hauppauge EEPROM reader is not built\n");
	memset(tvee, 0, sizeof(*tvee));
}
