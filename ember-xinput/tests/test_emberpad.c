// emberpad.c on the host: real hook and DualShock 2 code, with SIO2MAN, LOADCORE and the USB driver faked.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../iop/emberpad.c"

static int failed, checks;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

// ---- the console ----
struct irx_export_table _exp_emberpad;
static int registered, delay_ms, usb_at_ms = -1, idle_at_ms = -1, reboot_mode;
static UsbDriver *watch;
static u16 dev[9]; // idVendor/idProduct at the device descriptor's offsets 8 and 10
static int wired[2];      // a DualShock 2 on the port
static int sio2_calls;
static u8 last_in0;

int RegisterLibraryEntries(struct irx_export_table *e) { return registered++ ? -1 : 0; }
int ReleaseLibraryEntries(struct irx_export_table *e) { return 0; }
int SetRebootTimeLibraryHandlingMode(struct irx_export_table *e, int m) { reboot_mode = m; return 0; }
int CpuSuspendIntr(int *s) { return 0; }
int CpuResumeIntr(int s) { return 0; }
static int flushed;
void FlushIcache(void) { flushed++; }

static int lock = 1;

// The real bus: a wired pad answers with its own mark (0x99) in the first data byte; armed commands only.
static void real_transfer(sio2_transfer_data_t *td)
{
    int both = (td->regdata[1] & 3) == 1, port = td->regdata[0] & 3;
    sio2_calls++;
    lock = 1; // the transfer gives back the lock that PADMAN took
    last_in0 = td->in[0];
    memset(td->out, 0, td->in_size);
    td->stat6c = 0x1D100;
    if ((td->regdata[0] & 0xF0) != 0x40)
        return;
    if (!both) {
        if (wired[port] && td->in[0] == 1) { td->out[1] = 0x41; td->out[2] = 0x5A; td->out[3] = 0x99; td->stat6c = 0x1100; }
        return;
    }
    if (wired[0] && td->in[0] == 1) { td->out[1] = 0x41; td->out[3] = 0x99; td->stat6c = 0x1100; }
    if (wired[1] && td->in[9] == 1) { td->out[10] = 0x41; td->out[12] = 0x99; td->stat6c = 0x1100; }
}
static void other_transfer(sio2_transfer_data_t *td) { real_transfer(td); }
static void dummy(void) {}

static struct { iop_library_t lib; void *exp[70]; } sio2v1, sio2v2, loadcore_t;
static int have_v1, have_v2, later_registered, later_refused;
static int real_register(iop_library_t *l) { if (later_refused) return -1; later_registered++; return 0; }
void *QueryLibraryEntryTable(iop_library_t *l)
{
    if (!strncmp(l->name, "loadcore", 8)) return loadcore_t.exp;
    if (!strncmp(l->name, "sio2man", 8)) return l->version == 0x100 ? (have_v1 ? sio2v1.exp : NULL) : (have_v2 ? sio2v2.exp : NULL);
    return NULL;
}
static void fill(void **e, int n, void *t) { for (int i = 0; i < n; i++) e[i] = (void *)dummy; e[n] = NULL; if (t) { e[25] = t; e[49] = t; if (n > 51) e[51] = t; } }

// ---- the USB driver ----
ds34usb_device ds34pad[4];
static u8 status_[4], rum[4][2];
static u8 report[4][20];
int ds34usb_init(u8 p, u8 o) { CHECK(p == 3); return 1; }
int ds34usb_get_status(int p) { return status_[p]; }
int ds34usb_get_model(int p) { return MODEL_PS2; }
void ds34usb_set_rumble(u8 l, u8 r, int p) { rum[p][0] = l; rum[p][1] = r; }
void ds34usb_set_mode(int m, int lock, int p) { ds34pad[p].analog_btn = lock == 3 ? 3 : m; }
int ds34usb_get_data(u8 *d, int n, int p)
{
    int g = translate_pad_xinput(report[p], &ds34pad[p].ds2);
    if (g >= 0) padMacroPerform(&ds34pad[p].ds2, g);
    CHECK(n <= 18);
    memcpy(d, ds34pad[p].data, n);
    return ds34pad[p].analog_btn & 1;
}
int sceUsbdRegisterLdd(sceUsbdLddOps *d) { watch = (UsbDriver *)d; return 0; }
int sceUsbdTransferPipe(int id, void *d, u32 l, void *o, sceUsbdDoneCallback cb, void *a) { return 0; }
void *sceUsbdScanStaticDescriptor(int id, void *prev, unsigned char t) { return dev; }
int DelayThread(int us)
{
    delay_ms += us / 1000;
    if (idle_at_ms >= 0 && delay_ms >= idle_at_ms) { dev[4] = 0x2DC8; dev[5] = 0x3016; watch->probe(1); }
    if (usb_at_ms >= 0 && delay_ms >= usb_at_ms) status_[0] = DS34USB_STATE_RUNNING;
    return 0;
}

// ---- PADMAN ----
static u8 in[64], out[64];
static sio2_transfer_data_t td;
static void call(void **exp, int n) { CHECK(lock == 1); lock = 0; ((Sio2McProc)exp[n])(&td); }
static void one(void **exp, int port, int cmd, int a, int b)
{
    memset(&td, 0, sizeof td); memset(in, 0, sizeof in); memset(out, 0xEE, sizeof out);
    td.regdata[0] = 0x40 | port; td.in = in; td.out = out; td.in_size = td.out_size = 21;
    in[0] = 1; in[1] = cmd; in[3] = a; in[4] = b;
    call(exp, 25);
}
static void two(void **exp)
{
    memset(&td, 0, sizeof td); memset(in, 0, sizeof in); memset(out, 0xEE, sizeof out);
    td.regdata[0] = 0x40; td.regdata[1] = 0x41; td.in = in; td.out = out; td.in_size = td.out_size = 18;
    in[0] = 1; in[1] = 0x42; in[9] = 1; in[10] = 0x42;
    call(exp, 25);
}
static void settle(void **exp) { for (int i = 0; i < EMBERPAD_BLANK_POLLS; i++) { one(exp, 0, 0x42, 0, 0); CHECK(out[1] == 0); } sio2_calls = 0; }
static void rest(int p) { static const u8 r[20] = {0, 0x14}; memcpy(report[p], r, 20); }

static void boot(int v1, int v2)
{
    memset(pad, 0, sizeof pad); memset(ds34pad, 0, sizeof ds34pad); memset(status_, 0, sizeof status_);
    memset(guide_held, 0, sizeof guide_held);
    memset(pSio2man25, 0, sizeof pSio2man25); memset(pSio2man51, 0, sizeof pSio2man51);
    registered = delay_ms = sio2_calls = 0; seen_idle = 0; have_v1 = v1; have_v2 = v2;
    fill(sio2v1.exp, 58, (void *)real_transfer); fill(sio2v2.exp, 65, (void *)real_transfer);
    sio2v1.lib.caller = sio2v2.lib.caller = NULL; lock = 1;
    fill(loadcore_t.exp, 20, NULL); loadcore_t.exp[6] = (void *)real_register;
    rest(0); rest(1); wired[0] = wired[1] = 0;
}

int main(void)
{
    int i;
    void **e;

    // A pad that is ready at once, another after 700 ms, none, and the idle receiver whose pad takes 4 s.
    boot(1, 0); usb_at_ms = 700; CHECK(_start(0, NULL) == MODULE_RESIDENT_END); CHECK(delay_ms == 700 && pad[0].live); CHECK(reboot_mode == 2);
    CHECK(_start(0, NULL) == MODULE_NO_RESIDENT_END); // a second copy leaves
    boot(1, 0); usb_at_ms = -1; _start(0, NULL); CHECK(delay_ms == EMBERPAD_WAIT_MS && !pad[0].live);
    boot(1, 0); idle_at_ms = 300; usb_at_ms = 4000; _start(0, NULL); CHECK(delay_ms == 4000 && pad[0].live);
    idle_at_ms = -1;

    // The USB pad plays on port 1, on either generation of SIO2MAN and every entry PADMAN uses.
    for (i = 0; i < 2; i++) {
        boot(i == 0, i == 1); usb_at_ms = 50; _start(0, NULL); e = i ? sio2v2.exp : sio2v1.exp;
        settle(e);
        report[0][3] = 0x10; // A
        one(e, 0, 0x42, 0, 0);
        CHECK(sio2_calls == 1 && last_in0 == 0 && in[0] == 1 && td.stat6c == 0x1100);
        CHECK(out[0] == 0xFF && out[1] == 0x41 && out[2] == 0x5A && out[3] == 0xFF && out[4] == (u8)~0x40);
        in[0] = 1; call(e, i ? 51 : 49); CHECK(sio2_calls == 2 && out[1] == 0x41);
        wired[1] = 1; one(e, 1, 0x42, 0, 0); CHECK(sio2_calls == 3 && last_in0 == 1 && out[3] == 0x99); // port 2 stays wired
        td.regdata[0] = 0x80; in[0] = 0x81; call(e, 25); CHECK(sio2_calls == 4 && last_in0 == 0x81);        // a memory card
    }

    // The guide button is ANALOG: one press, one change; none when the program locked the mode.
    boot(1, 0); usb_at_ms = 50; _start(0, NULL); e = sio2v1.exp; settle(e);
    one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x41);
    report[0][3] = 0x04; for (i = 0; i < 5; i++) one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73);
    rest(0); one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73);
    report[0][3] = 0x04; one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x41); rest(0); one(e, 0, 0x42, 0, 0);
    one(e, 0, 0x43, 1, 0); one(e, 0, 0x44, 1, 2); CHECK(out[1] == 0xF3); one(e, 0, 0x43, 0, 0); // analog, unlocked
    one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73);
    report[0][3] = 0x04; one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x41); rest(0); one(e, 0, 0x42, 0, 0);
    one(e, 0, 0x44, 1, 3); one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73); // locked
    report[0][3] = 0x04; one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73); rest(0); one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0x73);

    // Rumble, mapped as libpad does: small motor in byte 3, big motor in byte 4.
    memset(in, 0xFF, sizeof in); in[0] = 1; in[1] = 0x4D; in[2] = 0; in[3] = 0; in[4] = 1; call(e, 25);
    one(e, 0, 0x42, 1, 0x80); CHECK(rum[0][0] == 0x80 && rum[0][1] == 1);

    // Unplugged: empty for a moment, then the wired pad; plugged again: empty, then the USB pad, set up afresh.
    wired[0] = 1; status_[0] = 0; sio2_calls = 0;
    for (i = 0; i < EMBERPAD_BLANK_POLLS; i++) { one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0 && td.stat6c == 0x1D100 && last_in0 == 0); }
    one(e, 0, 0x42, 0, 0); CHECK(last_in0 == 1 && out[3] == 0x99);
    status_[0] = DS34USB_STATE_RUNNING;
    for (i = 0; i < EMBERPAD_BLANK_POLLS; i++) { one(e, 0, 0x42, 0, 0); CHECK(out[1] == 0); }
    one(e, 0, 0x42, 0, 0); CHECK(last_in0 == 0 && out[1] == 0x41 && out[3] == 0xFF);

    // Both ports in one transfer: USB + wired, wired + USB, USB + USB, wired + wired.
    boot(1, 0); usb_at_ms = 50; _start(0, NULL); e = sio2v1.exp; wired[1] = 1; settle(e);
    two(e); CHECK(last_in0 == 0 && in[0] == 1 && out[1] == 0x41 && out[3] == 0xFF && out[12] == 0x99 && td.stat6c == 0x1100);
    status_[1] = DS34USB_STATE_RUNNING; for (i = 0; i <= EMBERPAD_BLANK_POLLS; i++) two(e);
    wired[0] = 1; sio2_calls = 0; two(e); wired[0] = 0; CHECK(sio2_calls == 1 && last_in0 == 0 && in[0] == 1 && in[9] == 1 && out[1] == 0x41 && out[10] == 0x41 && out[12] == 0xFF);
    status_[0] = 0; wired[0] = 1; for (i = 0; i <= EMBERPAD_BLANK_POLLS; i++) two(e);
    two(e); CHECK(in[9] == 1 && out[3] == 0x99 && out[10] == 0x41 && out[12] == 0xFF);
    status_[1] = 0; for (i = 0; i <= EMBERPAD_BLANK_POLLS; i++) two(e);
    two(e); CHECK(last_in0 == 1 && out[3] == 0x99 && out[12] == 0x99);

    // rom0:SIO2MAN loaded after us is hooked; refused because one is there, nothing changes.
    boot(0, 0); usb_at_ms = 50; _start(0, NULL);
    memcpy(sio2v1.lib.name, "sio2man", 8); fill(sio2v1.exp, 58, (void *)other_transfer);
    later_refused = 1; ((int (*)(iop_library_t *))loadcore_t.exp[6])(&sio2v1.lib); CHECK(sio2v1.exp[25] == (void *)other_transfer);
    later_refused = 0; later_registered = 0; CHECK(((int (*)(iop_library_t *))loadcore_t.exp[6])(&sio2v1.lib) == 0 && later_registered == 2);
    settle(sio2v1.exp); one(sio2v1.exp, 0, 0x42, 0, 0); CHECK(out[1] == 0x41);
    one(sio2v1.exp, 1, 0x42, 0, 0); CHECK(last_in0 == 1);

    // PADMAN linked before us (OSDMenu's MBR): its import stubs are sent to the hook; other imports, and other
    // libraries' clients, stay. A client with other stubs around, two clients, and a wired pad that was set up.
    {
        static struct { struct irx_import_table t; u32 s[10]; } a, b;
        u32 li = 0x24000000, other = JUMP(dummy), real = JUMP(real_transfer);
        boot(1, 0); usb_at_ms = 50; wired[0] = 1; flushed = 0;
        a.t.magic = b.t.magic = 0x41E00000; a.t.next = &b.t; b.t.next = NULL;
        u32 *sa = (u32 *)a.t.stubs, *sb = (u32 *)b.t.stubs;
        sa[0] = other; sa[1] = li | 23; sa[2] = real; sa[3] = li | 25; sa[4] = other; sa[5] = li | 26; sa[6] = sa[7] = 0;
        sb[0] = real; sb[1] = li | 49; sb[2] = sb[3] = 0;
        sio2v1.lib.caller = &a;
        _start(0, NULL);
        CHECK(sa[0] == other && sa[4] == other && sa[6] == 0 && sa[3] == (li | 25));
        CHECK(sa[2] == JUMP(hookSio2man25_1) && sb[0] == JUMP(hookSio2man25_1) && sb[2] == 0 && flushed);
        one(sio2v1.exp, 0, 0x42, 0, 0); CHECK(out[1] == 0 && td.stat6c == 0x1D100); // the wired pad goes away first
    }

    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
