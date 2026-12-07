/* SPDX-License-Identifier: GPL-2.0-only */
/* Making a USB device for a transport. Kernel side only. */

#ifndef QVN_USB_CORE_H
#define QVN_USB_CORE_H

#include <qvnusbdvb/usb.h>

/**
 * Makes a device and its interface over a transport.
 *
 * @param transport The transport, which must outlive the device.
 * @param speed One of the USB_SPEED_ values.
 * @return The interface, whose usb_dev is the device, or NULL when memory runs out.
 */
struct usb_interface *qvn_usb_interface_create(struct qvn_usb_transport *transport, uint8_t speed);

/**
 * Releases what qvn_usb_interface_create made, once no URB refers to it.
 *
 * @param intf The interface, or NULL.
 */
void qvn_usb_interface_destroy(struct usb_interface *intf);

#endif
