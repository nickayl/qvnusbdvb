/* SPDX-License-Identifier: GPL-2.0-only AND BSD-2-Clause */
/*
 * The USB calls em28xx makes, without a bound device yet.
 *
 * usb_register, usb_deregister and the URB, endpoint, interface data, pipe and error helpers are taken or
 * adapted from kernel/linux_usb.c of webcamd, Copyright (c) 2009-2021 Hans Petter Selasky, under the two clause
 * BSD licence reproduced in LICENSES/webcamd.txt. The driver list, the matching and the refused transfers are new.
 */

#include <qvnusbdvb/kernel.h>

/* The layout of a BSD LIST_HEAD, whose macro name Linux's list.h takes over. */
static struct {
	struct usb_driver *lh_first;
} qvn_usb_drivers;

int
usb_register(struct usb_driver *drv)
{
	atomic_lock();
	LIST_INSERT_HEAD(&qvn_usb_drivers, drv, linux_driver_list);
	atomic_unlock();
	return (0);
}

int
usb_deregister(struct usb_driver *drv)
{
	atomic_lock();
	LIST_REMOVE(drv, linux_driver_list);
	atomic_unlock();
	return (0);
}

const char *
qvn_usb_driver_for(uint16_t vendor, uint16_t product)
{
	const struct usb_driver *driver;
	const struct usb_device_id *id;
	const char *name = NULL;

	atomic_lock();
	LIST_FOREACH(driver, &qvn_usb_drivers, linux_driver_list) {
		/* A table ends with an entry that asks to match nothing. */
		for (id = driver->id_table; id != NULL && id->match_flags != 0; id++) {
			if ((id->match_flags & USB_DEVICE_ID_MATCH_DEVICE) == USB_DEVICE_ID_MATCH_DEVICE &&
			    id->idVendor == vendor && id->idProduct == product)
				name = driver->name;
		}
	}
	atomic_unlock();
	return (name);
}

/* Frees a URB when its last reference leaves, with its buffer when the driver asked so. */
static void
urb_destroy(struct kref *kref)
{
	struct urb *urb = container_of(kref, struct urb, kref);

	if (urb->transfer_flags & URB_FREE_BUFFER)
		kfree(urb->transfer_buffer);
	free(urb);
}

struct urb *
usb_alloc_urb(uint16_t iso_packets, uint16_t mem_flags)
{
	struct urb *urb;
	size_t size = sizeof(*urb) + (iso_packets * sizeof(urb->iso_frame_desc[0]));

	urb = calloc(1, size);
	if (urb != NULL) {
		kref_init(&urb->kref);
		INIT_LIST_HEAD(&urb->anchor_list);
		urb->number_of_packets = iso_packets;
	}
	return (urb);
}

void
usb_free_urb(struct urb *urb)
{
	if (urb != NULL)
		kref_put(&urb->kref, urb_destroy);
}

struct usb_device *
usb_get_dev(struct usb_device *dev)
{
	if (dev != NULL)
		get_device(&dev->dev);
	return (dev);
}

void
usb_put_dev(struct usb_device *dev)
{
	if (dev != NULL)
		put_device(&dev->dev);
}

void *
usb_get_intfdata(struct usb_interface *intf)
{
	return (intf->bsd_priv_sc);
}

void
usb_set_intfdata(struct usb_interface *intf, void *data)
{
	intf->bsd_priv_sc = data;
}

int
usb_endpoint_dir_in(const struct usb_endpoint_descriptor *epd)
{
	return ((epd->bEndpointAddress & USB_ENDPOINT_DIR_MASK) == USB_DIR_IN);
}

int
usb_endpoint_xfer_bulk(const struct usb_endpoint_descriptor *epd)
{
	return ((epd->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_BULK);
}

int
usb_endpoint_xfer_isoc(const struct usb_endpoint_descriptor *epd)
{
	return ((epd->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_ISOC);
}

void
usb_fill_bulk_urb(struct urb *urb, struct usb_device *dev, unsigned int pipe, void *transfer_buffer,
    int buffer_length, usb_complete_t complete_fn, void *context)
{
	urb->dev = dev;
	urb->pipe = pipe;
	urb->transfer_buffer = transfer_buffer;
	urb->transfer_buffer_length = buffer_length;
	urb->complete = complete_fn;
	urb->context = context;
}

void
usb_fill_int_urb(struct urb *urb, struct usb_device *dev, unsigned int pipe, void *transfer_buffer,
    int buffer_length, usb_complete_t complete_fn, void *context, int interval)
{
	usb_fill_bulk_urb(urb, dev, pipe, transfer_buffer, buffer_length, complete_fn, context);
	if (dev->speed == USB_SPEED_HIGH || dev->speed == USB_SPEED_SUPER || dev->speed == USB_SPEED_VARIABLE)
		urb->interval = 1 << (interval - 1);
	else
		urb->interval = interval;
	urb->start_frame = -1;
}

uint8_t
usb_pipetype(unsigned int pipe)
{
	return ((pipe >> 30) & 3);
}

unsigned int
usb_create_host_endpoint(struct usb_device *dev, uint8_t type, uint8_t ep)
{
	return ((type << 30) | ((ep & 0xFF) << 15) | ((dev->devnum & 0x7F) << 8) | (ep & USB_DIR_IN));
}

int
usb_translate_errors(int error_code)
{
	switch (error_code) {
	case 0:
	case -ENOMEM:
	case -ENODEV:
	case -EOPNOTSUPP:
		return (error_code);
	default:
		return (-EIO);
	}
}

/* No device is bound yet, so every transfer is refused aloud. */
static int
qvn_usb_unbound(const char *call)
{
	printk(KERN_ERR "qvnusbdvb: %s refused, device binding is not implemented\n", call);
	return (-ENOSYS);
}

int
usb_control_msg(struct usb_device *dev, unsigned int pipe, uint8_t request, uint8_t requesttype, uint16_t value,
    uint16_t index, void *data, uint16_t size, uint32_t timeout)
{
	return (qvn_usb_unbound(__func__));
}

int
usb_set_interface(struct usb_device *dev, uint8_t ifnum, uint8_t alternate)
{
	return (qvn_usb_unbound(__func__));
}

int
usb_clear_halt(struct usb_device *dev, unsigned int pipe)
{
	return (qvn_usb_unbound(__func__));
}

int
usb_submit_urb(struct urb *urb, uint16_t mem_flags)
{
	return (qvn_usb_unbound(__func__));
}

/* Nothing was ever submitted, so there is nothing to cancel. */
void
usb_kill_urb(struct urb *urb)
{
}
