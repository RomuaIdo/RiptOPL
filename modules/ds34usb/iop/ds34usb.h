#ifndef _DS34USB_H_
#define _DS34USB_H_

#include "irx.h"

#include <ds34common.h>

#define DS3     0
#define DS4     1
#define DS5     2 // PS5 DualSense; only reachable when built with DUALSENSE=1 (-DDS5_ENABLE)
#define SHANWAN 3 // ShanWan generic HID pad (SHANWAN_VID/SHANWAN_PS3_PID): input only
#define XINPUT  4 // Xbox 360 style pad, matched by its interface (XINPUT_IS_INTERFACE, ds34common.h)

#define MAX_BUFFER_SIZE 64 // Size of general purpose data buffer

typedef struct _usb_ds34
{
    int devId;
    int sema;
    int cmd_sema;
    int controlEndp;
    int interruptEndp;
    int outEndp;
    u8 status;
    u8 enabled;
    u8 lrum;
    u8 rrum;
    u8 update_rum;
    u8 oldled[4]; // rgb for ds4 and blink
    union
    {
        struct ds2report ds2;
        u8 data[18];
    };
    u8 type;
    // XINPUT: it reports only when something changes, so its report transfer stays queued and the menu,
    // which polls from its GUI thread, takes the state of the last one that completed instead of waiting
    volatile u8 xin_pending; // a report transfer is queued
    volatile u8 xin_done;    // one completed and is not read yet
    volatile int xin_result;
    u8 str_step;  // the string descriptor read before SET_CONFIGURATION
    u8 cfg_value; // the configuration it is set to after the strings
    u8 xrum_big;  // the motors as last sent
    u8 xrum_small;
} ds34usb_device;

enum eDS34USBStatus {
    DS34USB_STATE_DISCONNECTED = 0x00,
    DS34USB_STATE_AUTHORIZED = 0x01,
    DS34USB_STATE_CONFIGURED = 0x02,
    DS34USB_STATE_CONNECTED = 0x04,
    DS34USB_STATE_RUNNING = 0x08,
};

enum eHID {
    // {{{
    /* HID event flag */
    HID_FLAG_STATUS_REPORTED = 0x01,
    HID_FLAG_BUTTONS_CHANGED = 0x02,
    HID_FLAG_EXTENSION = 0x04,
    HID_FLAG_COMMAND_SUCCESS = 0x08,

    /* USB HID Transaction Header (THdr) */
    HID_USB_GET_REPORT_FEATURE = 0x03,
    HID_USB_SET_REPORT_OUTPUT = 0x02,
    HID_USB_DATA_INPUT = 0x01,

    /* Defines of various parameters for PS3 Game controller reports */
    PS3_F4_REPORT_ID = 0xF4,
    PS3_F4_REPORT_LEN = 0x04,

    PS3_01_REPORT_ID = 0x01,
    PS3_01_REPORT_LEN = 0x30,

    PS4_02_REPORT_ID = 0x02,
    PS4_11_REPORT_ID = 0x11,
    PS4_11_REPORT_LEN = 0x4D,
    // }}}
};

void mips_memcpy(void *, const void *, unsigned);
void mips_memset(void *, int, unsigned);

#endif
