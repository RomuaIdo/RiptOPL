/*
  emberpad: USB pads as DualShock 2 pads, for a program that reads its pads with the console's own PADMAN.

  The SIO2MAN hook and the DualShock 2 emulation are RiptOPL's PADEMU (modules/pademu/pademu.c):
  Copyright 2006-2008, Romz
  Copyright 2010, Polo
  Licenced under Academic Free License version 3.0
  Review OpenUsbLd README & LICENSE files for further details.

  What differs from PADEMU, which serves a game started by OPL:
  - No multitap, macros or VMC, and no smsutils (that library only exists inside OPL's in-game IOP).
  - A port is emulated only while a USB pad works on it. Otherwise the wired pad of that port is read as usual.
    When a port changes hands it reads as empty for a moment, so PADMAN sets the new pad up from the start.
  - A PADMAN that was loaded before is hooked too, and the real transfer always runs (see below).
  - The USB pads start with the module, not at the first poll, and the start waits a little for them.
  - The pad's guide (home) button is the DualShock's ANALOG button.
  - The USB host controller is stopped when the IOP reboots: a reboot does not stop it by itself, and it would go on
    writing into memory that by then belongs to other modules.
*/

#include "../../modules/pademu/pademu.h"
#include "../../modules/pademu/ds34usb.h"
#include "../../modules/pademu/padmacro.h"
#include "usbd.h"
#include "usbd_macro.h"
#include "emberpad.h"

IRX_ID("emberpad", 1, 1);

#define PORTS 2

#ifndef IMPORT_MAGIC
#define IMPORT_MAGIC 0x41E00000
#endif

#define DIGITAL_MODE 0x41
#define ANALOG_MODE  0x73
#define ANALOGP_MODE 0x79
#define CONFIG_MODE  0xF3

typedef struct
{
    u8 mode;
    u8 mode_p;
    u8 mode_id;
    u8 mode_cfg;
    u8 mode_lock;
    u8 enabled; // the port is ours for this transfer: a USB pad works on it, or it is changing hands
    u8 live;    // a USB pad works on it
    u8 blank;   // polls left to read as empty
    u8 lrum;
    u8 rrum;
    u8 mask[4];
} pad_status_t;

extern struct irx_export_table _exp_emberpad;
extern ds34usb_device ds34pad[];

static PtrRegisterLibraryEntires pRegisterLibraryEntires;
static Sio2McProc pSio2man25[2], pSio2man51[2];
static pad_status_t pad[PORTS];
static u8 guide_held[PORTS];

static void hookSio2man25_1(sio2_transfer_data_t *sd);
static void hookSio2man25_2(sio2_transfer_data_t *sd);
static void hookSio2man51_1(sio2_transfer_data_t *sd);
static void hookSio2man51_2(sio2_transfer_data_t *sd);

// ---- USB pads ---------------------------------------------------------------------------------------------------

/* A driver that takes nothing: it only notes what is plugged in, so that the start knows whether to wait. The 8BitDo
   receiver shows up as 2DC8:3016 (idle) until its pad connects, then again as the pad. */
static volatile u8 seen_idle;

static int watch_probe(int devId)
{
    UsbDeviceDescriptor *dev = (UsbDeviceDescriptor *)UsbGetDeviceStaticDescriptor(devId, NULL, USB_DT_DEVICE);

    if (dev != NULL && dev->idVendor == 0x2DC8 && dev->idProduct == 0x3016)
        seen_idle = 1;
    return 0;
}

static int watch_connect(int devId)
{
    return 0;
}

static UsbDriver watch_driver = {NULL, NULL, "emberpad", watch_probe, watch_connect, watch_connect};

/* Called by ds34usb.c with every report (PADEMU's macros are not here). ANALOG acts when the guide button goes down,
   and does nothing while the program holds the mode locked, as on a DualShock. */
bool padMacroPerform(struct ds2report *rep, bool special_button)
{
    int i;

    for (i = 0; i < PORTS; i++) {
        if (rep != &ds34pad[i].ds2)
            continue;
        if (special_button && !guide_held[i] && ds34pad[i].analog_btn < 2)
            ds34pad[i].analog_btn = !ds34pad[i].analog_btn;
        guide_held[i] = special_button;
    }
    return false;
}

static int usb_live(int port)
{
    return (ds34usb_get_status(port) & DS34USB_STATE_RUNNING) != 0;
}

static void port_reset(int port)
{
    pad_status_t *p = &pad[port];

    memset(p, 0, sizeof(*p));
    p->mode_id = DIGITAL_MODE;
    p->mask[0] = 0xFF;
    p->mask[1] = 0xFF;
    p->mask[2] = 0x03;
    p->lrum = 2;
    p->rrum = 2;
    ds34pad[port].analog_btn = 0;
    guide_held[port] = 0;
}

static void port_update(int port)
{
    int live = usb_live(port);

    if (live != pad[port].live) {
        port_reset(port);
        pad[port].live = live;
        pad[port].blank = EMBERPAD_BLANK_POLLS;
    }
    pad[port].enabled = pad[port].live || pad[port].blank;
}

// ---- DualShock 2 ------------------------------------------------------------------------------------------------

static const u8 pademu_data[6][6] = {
    {0x00, 0x00, 0x02, 0x00, 0x00, 0x5A},
    {0x03, 0x02, 0x00, 0x02, 0x01, 0x00},
    {0x00, 0x00, 0x01, 0x02, 0x00, 0x0A},
    {0x00, 0x00, 0x01, 0x01, 0x01, 0x14},
    {0x00, 0x00, 0x02, 0x00, 0x01, 0x00},
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};

// Returns 0 when the port reads as empty.
static int pademu_cmd(int port, u8 *in, u8 *out, int out_size)
{
    pad_status_t *p = &pad[port];
    int i;

    memset(out, 0x00, out_size);

    if (p->blank) {
        p->blank--;
        return 0;
    }
    if (!p->live)
        return 0;

    out[0] = 0xFF;
    out[1] = CONFIG_MODE;
    out[2] = 0x5A;

    switch (in[1]) {
        case 0x40: // set vref param
            memcpy(&out[3], &pademu_data[0], 6);
            break;

        case 0x41: // query button mask
            if (p->mode_id != DIGITAL_MODE) {
                memcpy(&out[3], p->mask, 4);
                out[7] = 0x00;
                out[8] = 0x5A;
            }
            break;

        case 0x43: // enter/exit config mode
            if (p->mode_cfg) {
                p->mode_cfg = in[3];
                break;
            }
            p->mode_cfg = in[3];
            // fall through
        case 0x42: // read data
            if (in[1] == 0x42)
                ds34usb_set_rumble(in[p->lrum], in[p->rrum], port);

            // The driver always has 18 bytes; a transfer may ask for fewer.
            i = ds34usb_get_data(&out[3], out_size - 3 > 18 ? 18 : out_size - 3, port);

            if (p->mode_lock == 0 && p->mode != i) { // the ANALOG button
                p->mode = i;
                p->mode_id = i ? ANALOG_MODE : DIGITAL_MODE;
            }
            out[1] = p->mode_id;
            break;

        case 0x44: // set mode and lock: 3 locks it, 2 leaves the ANALOG button working
            p->mode = in[3];
            p->mode_lock = in[4] == 3;
            if (p->mode)
                p->mode_id = p->mode_p ? ANALOGP_MODE : ANALOG_MODE;
            else
                p->mode_id = DIGITAL_MODE;
            ds34usb_set_mode(p->mode, in[4], port);
            break;

        case 0x45: // query model and mode
            memcpy(&out[3], &pademu_data[1], 6);
            out[5] = p->mode;
            out[3] = ds34usb_get_model(port);
            break;

        case 0x46: // query act
            memcpy(&out[3], &pademu_data[in[3] == 0x00 ? 2 : 3], 6);
            break;

        case 0x47: // query comb
            memcpy(&out[3], &pademu_data[4], 6);
            break;

        case 0x4C: // query mode
            out[6] = in[3] == 0x00 ? 0x04 : 0x07;
            break;

        case 0x4D: // set act align
            memcpy(&out[3], &pademu_data[5], 6);
            for (i = 0; i < 6; i++) {
                if (in[3 + i] == 0x00)
                    p->rrum = i + 3;
                if (in[3 + i] == 0x01)
                    p->lrum = i + 3;
            }
            break;

        case 0x4F: // set button info
            p->mode_id = ANALOGP_MODE;
            p->mode_p = 1;
            out[8] = 0x5A;
            memcpy(p->mask, &in[3], 4);
            break;
    }
    return 1;
}

// ---- SIO2MAN ----------------------------------------------------------------------------------------------------

// Where the second pad's command starts in a transfer that polls both ports, or 0.
static int second_cmd(const sio2_transfer_data_t *td)
{
    static const u8 at[3] = {5, 9, 21};
    unsigned int i;

    for (i = 0; i < 3; i++) {
        int n = at[i];
        if (n + 3 < (int)td->in_size && td->in[n] == 0x01 && (td->in[n + 1] & 0xF0) == 0x40 && td->in[n + 2] == 0x00)
            return n;
    }
    return 0;
}

/* The real transfer always runs, with our commands disarmed: the console's PADMAN takes SIO2MAN's lock before a
   transfer and leaves it to the transfer to give it back, so one that never ran would stop PADMAN for good. */
static void hookSio2man(sio2_transfer_data_t *td, Sio2McProc sio2proc)
{
    int port = td->regdata[0] & 0x03, both = (td->regdata[1] & 0x03) == 1;
    int second, there = 0;

    // Only pad commands (01 4x) on the console's two ports; memory cards and the rest go straight through.
    if ((td->regdata[0] & 0xF0) != 0x40 || td->in[0] != 0x01 || port >= PORTS) {
        sio2proc(td);
        return;
    }

    if (!both) {
        port_update(port);
        if (!pad[port].enabled) {
            sio2proc(td);
            return;
        }
        td->in[0] = 0x00;
        sio2proc(td);
        td->in[0] = 0x01;
        td->stat70 = 0x0F;
        td->stat6c = pademu_cmd(port, td->in, td->out, td->in_size) ? 0x1100 : 0x1D100;
        return;
    }

    // Both ports in one transfer.
    port_update(0);
    port_update(1);
    second = second_cmd(td);
    if (second == 0 || (!pad[0].enabled && !pad[1].enabled)) {
        sio2proc(td);
        return;
    }
    if (pad[0].enabled)
        td->in[0] = 0x00;
    if (pad[1].enabled)
        td->in[second] = 0x00;
    sio2proc(td);
    td->in[0] = 0x01;
    td->in[second] = 0x01;
    if (pad[0].enabled)
        there |= pademu_cmd(0, td->in, td->out, second);
    else
        there = 1; // wired: the answer is in place
    if (pad[1].enabled)
        there |= pademu_cmd(1, &td->in[second], &td->out[second], td->in_size - second);
    else
        there = 1;
    td->stat70 = 0x0F;
    td->stat6c = there ? 0x1100 : 0x1D100;
}

static void hookSio2man25_1(sio2_transfer_data_t *sd)
{
    hookSio2man(sd, pSio2man25[0]);
}

static void hookSio2man25_2(sio2_transfer_data_t *sd)
{
    hookSio2man(sd, pSio2man25[1]);
}

static void hookSio2man51_1(sio2_transfer_data_t *sd)
{
    hookSio2man(sd, pSio2man51[0]);
}

static void hookSio2man51_2(sio2_transfer_data_t *sd)
{
    hookSio2man(sd, pSio2man51[1]);
}

#define JUMP(f) (0x08000000 | (((uiptr)(f) >> 2) & 0x03FFFFFF))

/* A module linked before the hook jumps straight to the old function: LOADCORE wrote the address into its import
   stubs. OSDMenu's MBR, which starts PSBBN's games, has rom0:PADMAN running before us and does not reboot the IOP. */
static void relink_clients(void *exp, void *from, void *to)
{
    struct irx_import_table *client = (struct irx_import_table *)((iop_library_t *)exp - 1)->caller;
    int state;

    if (from == NULL || from == to)
        return;
    CpuSuspendIntr(&state);
    for (; client != NULL && client->magic == IMPORT_MAGIC; client = client->next) {
        u32 *stub;
        for (stub = (u32 *)client->stubs; stub[0] != 0 && stub[1] >> 26 == 9; stub += 2) // j <function>; li $0, <entry>
            if (stub[0] == JUMP(from))
                stub[0] = JUMP(to);
    }
    CpuResumeIntr(state);
    FlushIcache();
}

static void InstallSio2manHook(void *exp, int ver)
{
    Sio2McProc hook25 = ver ? hookSio2man25_2 : hookSio2man25_1;
    Sio2McProc hook51 = ver ? hookSio2man51_2 : hookSio2man51_1;
    void *old;

    /* entry #25 (used by MCMAN and old PADMAN) */
    old = HookExportEntry(exp, 25, hook25);
    relink_clients(exp, old, hook25);
    if (old != hook25 && old != hook51)
        pSio2man25[ver] = old;
    /* entry #49/#51 (used by MC2_* modules and PADMAN) */
    old = HookExportEntry(exp, 49 + (ver * 2), hook51);
    if (old != hook25)
        relink_clients(exp, old, hook51);
    if (old != hook25 && old != hook51)
        pSio2man51[ver] = old;
    else if (old == hook25)
        pSio2man51[ver] = pSio2man25[ver];
}

/* LOADCORE's RegisterLibraryEntries: a SIO2MAN loaded later (the program's own rom0:SIO2MAN) is hooked too. */
static int hookRegisterLibraryEntires(iop_library_t *lib)
{
    if (!memcmp(lib->name, "sio2man", 8)) {
        int ret = pRegisterLibraryEntires(lib);
        if (ret != 0)
            return ret; // another one is there already, and is hooked
        ReleaseLibraryEntries((struct irx_export_table *)lib);
        InstallSio2manHook(&lib[1], GetExportTableSize(&lib[1]) >= 61);
    }
    return pRegisterLibraryEntires(lib);
}

static int install_sio2hook(void)
{
    void *exp = GetExportTable("loadcore", 0x100);

    if (exp == NULL)
        return 0;
    pRegisterLibraryEntires = (PtrRegisterLibraryEntires)HookExportEntry(exp, 6, hookRegisterLibraryEntires);

    exp = GetExportTable("sio2man", 0x100);
    if (exp != NULL)
        InstallSio2manHook(exp, 0);
    exp = GetExportTable("sio2man", 0x200);
    if (exp != NULL)
        InstallSio2manHook(exp, 1);
    return 1;
}

// ---- module -----------------------------------------------------------------------------------------------------

int _start(int argc, char *argv[])
{
    int port, waited;

    if (RegisterLibraryEntries(&_exp_emberpad) != 0)
        return MODULE_NO_RESIDENT_END; // already here

    SetRebootTimeLibraryHandlingMode(&_exp_emberpad, 2); // calls _exit at an IOP reboot

    if (!ds34usb_init((1 << PORTS) - 1, 0)) {
        ReleaseLibraryEntries(&_exp_emberpad);
        return MODULE_NO_RESIDENT_END;
    }
    UsbRegisterDriver(&watch_driver);

    for (waited = 0; waited < (seen_idle ? EMBERPAD_WAIT_IDLE_MS : EMBERPAD_WAIT_MS); waited += 50) {
        if (usb_live(0))
            break;
        DelayThread(50 * 1000);
    }

    for (port = 0; port < PORTS; port++) {
        port_reset(port);
        pad[port].live = usb_live(port);
        // PADMAN may be running already, with the wired pad set up.
        pad[port].blank = pad[port].live ? EMBERPAD_BLANK_POLLS : 0;
    }

    // Last: from here on the ports are ours whenever a USB pad works. Once hooked, the module must stay.
    install_sio2hook();
    return MODULE_RESIDENT_END;
}

#ifndef EMBERPAD_HOST_TEST
#define OHCI_HcControl          (*(volatile u32 *)0xBF801604)
#define OHCI_HcCommandStatus    (*(volatile u32 *)0xBF801608)
#define OHCI_HcInterruptDisable (*(volatile u32 *)0xBF801614)

// At an IOP reboot. The way cdvdman_usb_host_stop (modules/iopcore/cdvdman/cdvdman.c) does it for OPL's games.
void _exit(int mode)
{
    if ((OHCI_HcControl & 0xC0) == 0x80) { // UsbOperational
        int i;

        OHCI_HcInterruptDisable = ~0;
        OHCI_HcCommandStatus = 1; // HCR
        OHCI_HcControl = 0;
        for (i = 0; (OHCI_HcCommandStatus & 1) && i < 1000; i++)
            ;
    }
}
#endif
