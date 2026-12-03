/*
 * vm_usb.h -- USB passthrough from this PC to a Windows guest over USB/IP.
 *
 * Optional. It drives two third-party programs and installs neither until
 * the user asks for it:
 *   - on this PC, usbipd-win (dorssel/usbipd-win, GPL-3.0): the USB/IP
 *     server and the capture driver. App Sandbox runs its usbipd.exe.
 *   - in the guest, USBip (vadimgrn/usbip-win2): the client and a virtual
 *     USB host controller. Its usbip.exe is run through the command channel.
 *
 * A device is shared (bound) only for as long as it is connected to a VM:
 * attach binds it and tells the guest to import it from the host's NAT
 * address; detach unbinds it, which also takes it away from the guest.
 *
 * Windows refuses to hand over a device that a program on this PC has open
 * (a game controller receiver held by Steam or the GameInput service, an RGB
 * tool's device). Attach then binds it "forced" (usbipd's own driver takes
 * the device) and re-plugs it by cycling its hub port, which no program can
 * veto; see attach_forced. Storage devices are never taken that way.
 *
 * vm_usb_list is quick (one usbipd.exe run, about 60 ms). The attach, detach
 * and setup calls block for seconds: call them from a worker thread.
 */
#ifndef VM_USB_H
#define VM_USB_H

#include <windows.h>
#include "vm_exec.h"

#define VM_USB_MAX_DEVICES 24

typedef struct {
    wchar_t bus_id[16];         /* usbipd's name for the port, e.g. "1-12" */
    wchar_t description[160];
    wchar_t vid_pid[12];        /* "046d:c539", or empty */
    wchar_t instance_id[200];   /* device instance id on this PC ("USB\VID_...\serial") */
    BOOL    shared;             /* bound in usbipd */
    BOOL    attached;           /* a client has it */
    wchar_t client[48];         /* that client's IP address */
} VmUsbDevice;

typedef struct {
    int         count;
    VmUsbDevice dev[VM_USB_MAX_DEVICES];
} VmUsbList;

/* usbipd-win is installed on this PC. */
BOOL vm_usb_host_ready(void);

/* The USB devices connected to this PC. FALSE when usbipd-win is missing or
   did not answer. Also stops sharing devices this app shared that no VM
   holds any more. */
BOOL vm_usb_list(VmUsbList *out);

/* The guest has the USB/IP client. FALSE also when it cannot be asked. */
BOOL vm_usb_guest_ready(const AsbGuestTarget *vm);

/* Connect the device to the guest. guest_ip is the VM's NAT address
   ("192.168.42.2"); the guest reaches this PC at the .1 of that network.
   FALSE with a sentence for the user in msg. */
BOOL vm_usb_attach(const AsbGuestTarget *vm, const char *guest_ip, const wchar_t *bus_id,
                   BOOL low_latency, wchar_t *msg, size_t msg_chars);

/* Give the device back to this PC. */
BOOL vm_usb_detach(const wchar_t *bus_id, wchar_t *msg, size_t msg_chars);

/* Download (pinned version, SHA-256 and signature checked) and install what
   is missing: usbipd-win on this PC, the client in the guest (vm may be
   NULL: this PC only). msg says what was done or what failed. */
BOOL vm_usb_setup(const AsbGuestTarget *vm, wchar_t *msg, size_t msg_chars);

/* Stop sharing every device this app shared (the app is closing). */
void vm_usb_release_all(void);

/* What vm_usb_setup installs, for the question asked before it. */
#define VM_USB_HOST_PRODUCT   L"usbipd-win 5.3.0"
#define VM_USB_GUEST_PRODUCT  L"USBip 0.9.8.1 (usbip-win2)"

#endif
