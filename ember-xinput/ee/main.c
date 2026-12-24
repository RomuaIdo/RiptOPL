/*
  ember-xinput: starts Ember (PS1 emulator by Gageformer, https://github.com/Gageformer/Ember) with USB pads.

  It loads a USB host driver and emberpad (../iop) and then runs the ember.elf beside it, unmodified, with the same
  arguments. It follows Ember's rules for launchers: the IOP is never reset, so the storage drivers of whoever
  started us stay, and argv[0] is the full path of ember.elf. If the drivers do not load, Ember starts all the same,
  with the wired pads only.

  Linked at 16 MB (see Makefile), out of the way of ember.elf's own image, so that it can load it directly.
*/
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <debug.h>
#include <string.h>
#include <ps2sdkapi.h>

extern unsigned char usbd_irx[], usbd_irx_end[], emberpad_irx[], emberpad_irx_end[];

DISABLE_EXTRA_TIMERS_FUNCTIONS();
PS2_DISABLE_AUTOSTART_PTHREAD();

#define MAX_ARGS 15

static char ember_path[256];

// "<folder>/ember.elf" for our own "<folder>/<anything>.elf"
static int find_ember(const char *self)
{
    static const char name[] = "ember.elf";
    const char *p, *end = NULL;

    for (p = self; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            end = p + 1;
    if (end == NULL || (size_t)(end - self) + sizeof(name) > sizeof(ember_path))
        return 0;
    memcpy(ember_path, self, end - self);
    memcpy(ember_path + (end - self), name, sizeof(name));
    return strcasecmp(self, ember_path) != 0; // never start ourselves
}

// Ember goes on with the wired pads, but say why the USB ones will not work. About 5 s.
static void warn(int usbd, int usbd_res, int pad, int pad_res)
{
    volatile u64 *csr = (volatile u64 *)0x12001000;
    int i;

    init_scr();
    scr_printf("\n\n  ember-xinput: the USB pad driver did not start (usbd %d/%d, emberpad %d/%d)\n", usbd, usbd_res, pad, pad_res);
    for (i = 0; i < 300; i++) {
        *csr = 8; // VSINT
        while (!(*csr & 8))
            ;
    }
}

static void fail(const char *why, int code)
{
    init_scr();
    scr_printf("\n\n  ember-xinput: %s (%d)\n  %s\n", why, code, ember_path);
    SleepThread();
}

int main(int argc, char *argv[])
{
    static t_ExecData ember;
    char *args[MAX_ARGS + 1];
    int i, res, ret, usbd, usbd_res = 0;

    if (argc < 1 || argv[0] == NULL || !find_ember(argv[0]))
        fail("started without its full path", argc);

    sceSifInitRpc(0);
    SifLoadFileInit();
    sbv_patch_enable_lmb(); // does nothing when the launcher before us has done it

    // Both refuse to load twice, so a USB driver that is already there (games on USB) is used instead.
    usbd = SifExecModuleBuffer(usbd_irx, usbd_irx_end - usbd_irx, 0, NULL, &usbd_res);
    ret = res = -1;
    if (usbd >= 0)
        ret = SifExecModuleBuffer(emberpad_irx, emberpad_irx_end - emberpad_irx, 0, NULL, &res);
    if (ret < 0 || (res & 3) == 1) // not loaded, or it did not stay
        warn(usbd, usbd_res, ret, res);

    ret = SifLoadElf(ember_path, &ember);
    if (ret < 0 || ember.epc == 0)
        fail("cannot load Ember", ret);

    args[0] = ember_path;
    if (argc > MAX_ARGS)
        argc = MAX_ARGS;
    for (i = 1; i < argc; i++)
        args[i] = argv[i];

    SifLoadFileExit();
    sceSifExitRpc();
    sceSifExitCmd();
    FlushCache(0);
    FlushCache(2);
    ExecPS2((void *)ember.epc, (void *)ember.gp, argc, args);
    return 0;
}
