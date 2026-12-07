/* SPDX-License-Identifier: GPL-2.0-only AND BSD-2-Clause */
/*
 * The Linux USB calls em28xx makes, over a transport.
 *
 * usb_register, usb_deregister and the URB, endpoint, interface data, pipe and error helpers are taken or
 * adapted from kernel/linux_usb.c of webcamd, Copyright (c) 2009-2021 Hans Petter Selasky, under the two clause
 * BSD licence reproduced in LICENSES/webcamd.txt. The rest is new.
 */

#include <qvnusbdvb/kernel.h>

#include "usb_core.h"

/* The layout of a BSD LIST_HEAD, whose macro name Linux's list.h takes over. */
static struct {
	struct usb_driver *lh_first;
} qvn_usb_drivers;

/* What a URB needs from the transport; kept in hcpriv from its first submission to its release. */
struct qvn_urb {
	struct qvn_usb_transfer *transfer;
	struct qvn_usb_iso_packet *packets;
};

/* A device made for one transport, with the single interface em28xx drives. */
struct qvn_usb_node {
	struct usb_device device;
	struct usb_interface interface;
};

static struct qvn_usb_transport *
qvn_transport_of(struct usb_device *dev)
{
	return ((struct qvn_usb_transport *)dev->bsd_udev);
}

struct usb_interface *
qvn_usb_interface_create(struct qvn_usb_transport *transport, uint8_t speed)
{
	struct qvn_usb_node *node = kzalloc(sizeof(*node), GFP_KERNEL);

	if (node == NULL)
		return (NULL);
	node->device.bsd_udev = (struct libusb20_device *)transport;
	node->device.speed = speed;
	node->device.devnum = 1;
	node->interface.usb_dev = &node->device;
	node->interface.dev.parent = &node->device.dev;
	dev_set_name(&node->interface.dev, "qvnusbdvb");
	return (&node->interface);
}

void
qvn_usb_interface_destroy(struct usb_interface *intf)
{
	if (intf != NULL)
		kfree(container_of(intf, struct qvn_usb_node, interface));
}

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

/* The errno a call answers when it cannot be carried out. */
static int
qvn_errno_of_call(enum qvn_usb_status status)
{
	switch (status) {
	case QVN_USB_OK:
		return (0);
	case QVN_USB_TIMED_OUT:
		return (-ETIMEDOUT);
	case QVN_USB_STALLED:
		return (-EPIPE);
	case QVN_USB_DISCONNECTED:
		return (-ENODEV);
	case QVN_USB_CANCELLED:
		return (-ECONNRESET);
	case QVN_USB_OVERFLOW:
		return (-EOVERFLOW);
	case QVN_USB_FAILED:
		return (-EPROTO);
	case QVN_USB_BUSY:
		return (-EBUSY);
	case QVN_USB_REFUSED:
		return (-EPERM);
	}
	return (-EPROTO);
}

/* The status a completed URB carries, as Linux host controllers set it. */
static int
qvn_errno_of_completion(enum qvn_usb_status status, int killed)
{
	if (status == QVN_USB_DISCONNECTED)
		return (-ESHUTDOWN);
	if (status == QVN_USB_CANCELLED)
		return (killed ? -ENOENT : -ECONNRESET);
	return (qvn_errno_of_call(status));
}

/* Frees a URB when its last reference leaves, with its buffer when the driver asked so. */
static void
urb_destroy(struct kref *kref)
{
	struct urb *urb = container_of(kref, struct urb, kref);
	struct qvn_urb *state = urb->hcpriv;

	if (state != NULL) {
		qvn_usb_transfer_destroy(state->transfer);
		kfree(state->packets);
		kfree(state);
	}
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
	return (((unsigned int)type << 30) | ((ep & 0xFF) << 15) | ((dev->devnum & 0x7F) << 8) | (ep & USB_DIR_IN));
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

/* Runs on the completion thread of the transport. */
static void
qvn_urb_done(void *context, enum qvn_usb_status status, uint32_t actual_length)
{
	struct urb *urb = context;
	struct qvn_urb *state = urb->hcpriv;
	int killed;
	int i;

	atomic_lock();
	killed = urb->reject != 0;
	atomic_unlock();

	urb->actual_length = actual_length;
	urb->error_count = 0;
	for (i = 0; i < urb->number_of_packets; i++) {
		urb->iso_frame_desc[i].actual_length = state->packets[i].actual_length;
		urb->iso_frame_desc[i].status = qvn_errno_of_completion(state->packets[i].status, killed);
		if (urb->iso_frame_desc[i].status != 0)
			urb->error_count++;
	}
	urb->status = qvn_errno_of_completion(status, killed);
	if (urb->status == 0 && (urb->transfer_flags & URB_SHORT_NOT_OK) && (urb->pipe & USB_DIR_IN) &&
	    actual_length < urb->transfer_buffer_length)
		urb->status = -EREMOTEIO;
	urb->complete(urb);
	/* The reference taken at submission. */
	kref_put(&urb->kref, urb_destroy);
}

int
usb_submit_urb(struct urb *urb, uint16_t mem_flags)
{
	struct qvn_usb_request request = {};
	struct qvn_urb *state;
	enum qvn_usb_status status;
	int i;

	if (urb == NULL || urb->dev == NULL || urb->complete == NULL)
		return (-EINVAL);
	if (qvn_transport_of(urb->dev) == NULL)
		return (-ENODEV);

	switch (usb_pipetype(urb->pipe)) {
	case PIPE_CONTROL:
		if (urb->setup_packet == NULL)
			return (-EINVAL);
		request.type = QVN_USB_CONTROL;
		memcpy(request.setup, urb->setup_packet, sizeof(request.setup));
		break;
	case PIPE_BULK:
		request.type = QVN_USB_BULK;
		request.endpoint = usb_pipeendpoint(urb->pipe) | (urb->pipe & USB_DIR_IN);
		break;
	case PIPE_ISOCHRONOUS:
		request.type = QVN_USB_ISOCHRONOUS;
		request.endpoint = usb_pipeendpoint(urb->pipe) | (urb->pipe & USB_DIR_IN);
		break;
	case PIPE_INTERRUPT:
		printk(KERN_ERR "qvnusbdvb: interrupt URBs are not carried\n");
		return (-ENOSYS);
	}

	state = urb->hcpriv;
	if (state == NULL) {
		state = kzalloc(sizeof(*state), GFP_KERNEL);
		if (state == NULL)
			return (-ENOMEM);
		state->transfer = qvn_usb_transfer_create();
		state->packets = kzalloc(sizeof(state->packets[0]) * (urb->number_of_packets + 1), GFP_KERNEL);
		if (state->transfer == NULL || state->packets == NULL) {
			qvn_usb_transfer_destroy(state->transfer);
			kfree(state->packets);
			kfree(state);
			return (-ENOMEM);
		}
		urb->hcpriv = state;
	}
	for (i = 0; i < urb->number_of_packets; i++) {
		state->packets[i].offset = urb->iso_frame_desc[i].offset;
		state->packets[i].length = urb->iso_frame_desc[i].length;
		state->packets[i].actual_length = 0;
		state->packets[i].status = QVN_USB_OK;
	}
	request.buffer = urb->transfer_buffer;
	request.length = urb->transfer_buffer_length;
	request.packets = state->packets;
	request.packet_count = urb->number_of_packets;

	urb->status = -EINPROGRESS;
	kref_get(&urb->kref);
	status = qvn_usb_submit(qvn_transport_of(urb->dev), state->transfer, &request, 0, qvn_urb_done, urb);
	if (status != QVN_USB_OK) {
		urb->status = qvn_errno_of_call(status);
		kref_put(&urb->kref, urb_destroy);
		return (qvn_errno_of_call(status));
	}
	return (0);
}

void
usb_kill_urb(struct urb *urb)
{
	struct qvn_urb *state;
	uint32_t held;

	if (urb == NULL || urb->dev == NULL || urb->hcpriv == NULL)
		return;
	state = urb->hcpriv;
	atomic_lock();
	urb->reject++;
	atomic_unlock();
	/* The completion being waited for takes the lock that spin_lock maps to. */
	held = atomic_drop();
	qvn_usb_kill(qvn_transport_of(urb->dev), state->transfer);
	atomic_pickup(held);
	atomic_lock();
	urb->reject--;
	atomic_unlock();
}

int
usb_control_msg(struct usb_device *dev, unsigned int pipe, uint8_t request, uint8_t requesttype, uint16_t value,
    uint16_t index, void *data, uint16_t size, uint32_t timeout)
{
	const uint8_t setup[8] = {
		requesttype, request, value & 0xFF, value >> 8, index & 0xFF, index >> 8, size & 0xFF, size >> 8,
	};
	enum qvn_usb_status status;
	uint32_t actual = 0;
	uint32_t held;

	if (qvn_transport_of(dev) == NULL)
		return (-ENODEV);
	held = atomic_drop();
	status = qvn_usb_control(qvn_transport_of(dev), setup, data, size, timeout, &actual);
	atomic_pickup(held);
	return (status == QVN_USB_OK ? (int)actual : qvn_errno_of_call(status));
}

int
usb_set_interface(struct usb_device *dev, uint8_t ifnum, uint8_t alternate)
{
	enum qvn_usb_status status;
	uint32_t held;

	if (qvn_transport_of(dev) == NULL)
		return (-ENODEV);
	held = atomic_drop();
	status = qvn_usb_set_interface(qvn_transport_of(dev), ifnum, alternate);
	atomic_pickup(held);
	return (qvn_errno_of_call(status));
}

int
usb_clear_halt(struct usb_device *dev, unsigned int pipe)
{
	enum qvn_usb_status status;
	uint32_t held;

	if (qvn_transport_of(dev) == NULL)
		return (-ENODEV);
	held = atomic_drop();
	status = qvn_usb_clear_halt(qvn_transport_of(dev), usb_pipeendpoint(pipe) | (pipe & USB_DIR_IN));
	atomic_pickup(held);
	return (qvn_errno_of_call(status));
}

void
usb_fill_control_urb(struct urb *urb, struct usb_device *dev, unsigned int pipe, unsigned char *setup_packet,
    void *transfer_buffer, int buffer_length, usb_complete_t complete_fn, void *context)
{
	usb_fill_bulk_urb(urb, dev, pipe, transfer_buffer, buffer_length, complete_fn, context);
	urb->setup_packet = setup_packet;
}
