#pragma once
// This target does not configure RGB_MATRIX_SLEEP/USB suspension here.
#ifdef K1_VENDOR_TEST
typedef struct { int state; } USBDriver;
extern USBDriver USBD1;
#define USB_DRIVER USBD1
#define USB_STOP 0
#define USB_ACTIVE 1
#define USB_SUSPENDED 2
void usbStop(USBDriver *driver);
void usbDisconnectBus(USBDriver *driver);
void usb_event_queue_init(void);
void usb_event_queue_task(void);
void init_usb_driver(USBDriver *driver);
void usbWakeupHost(USBDriver *driver);
#endif
