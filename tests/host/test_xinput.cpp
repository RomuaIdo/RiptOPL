// XInput (Xbox 360 style) pads: translate_pad_xinput (include/ds34common.h), which PADEMU and the menu's ds34usb
// both use. The reports are laid out as the 8BitDo Ultimate C 2.4G (2DC8:3106) sends them, captured on a PC.
#include <stdint.h>
#include <string.h>
#include "../../include/ds34common.h"
#include "check.h"

// A report at rest: nothing held, sticks centred, the receiver's constant tail.
static void rest(uint8_t r[20])
{
    static const uint8_t base[20] = {0x00, 0x14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x16, 0x16, 0x30, 0x67, 0x00, 0x10};
    memcpy(r, base, 20);
}

static void stick(uint8_t r[20], int at, int16_t v)
{
    r[at] = (uint8_t)(v & 0xFF);
    r[at + 1] = (uint8_t)((uint16_t)v >> 8);
}

// The DS2 buttons held (active-high), from the active-low word.
static unsigned held(const struct ds2report &d) { return (uint16_t)~d.nButtonState; }

static struct ds2report run(const uint8_t r[20], int *guide)
{
    struct ds2report d;
    memset(&d, 0xAA, sizeof(d));
    *guide = translate_pad_xinput(r, &d);
    return d;
}

static void test_rest()
{
    uint8_t r[20];
    int guide;
    rest(r);
    struct ds2report d = run(r, &guide);
    CHECK(guide == 0);
    CHECK(held(d) == 0);
    CHECK(d.LeftStickX == 128 && d.LeftStickY == 127 && d.RightStickX == 128 && d.RightStickY == 127);
    CHECK(d.PressureCross == 0 && d.PressureL2 == 0 && d.PressureR2 == 0 && d.PressureUp == 0);
}

static void test_each_button()
{
    struct
    {
        int byte;
        uint8_t bit;
        unsigned ds2;
    } map[] = {
        {2, 0x01, DS2ButtonUp},
        {2, 0x02, DS2ButtonDown},
        {2, 0x04, DS2ButtonLeft},
        {2, 0x08, DS2ButtonRight},
        {2, 0x10, DS2ButtonStart},
        {2, 0x20, DS2ButtonSelect},
        {2, 0x40, DS2ButtonL3},
        {2, 0x80, DS2ButtonR3},
        {3, 0x01, DS2ButtonL1},
        {3, 0x02, DS2ButtonR1},
        {3, 0x10, DS2ButtonCross},
        {3, 0x20, DS2ButtonCircle},
        {3, 0x40, DS2ButtonSquare},
        {3, 0x80, DS2ButtonTriangle},
    };
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        uint8_t r[20];
        int guide;
        rest(r);
        r[map[i].byte] = map[i].bit;
        struct ds2report d = run(r, &guide);
        if (held(d) != map[i].ds2)
            fprintf(stderr, "  byte %d bit %02x -> %04x, want %04x\n", map[i].byte, map[i].bit, held(d), map[i].ds2);
        CHECK(held(d) == map[i].ds2);
        CHECK(guide == 0);
    }
}

static void test_pressure_follows_buttons()
{
    uint8_t r[20];
    int guide;
    rest(r);
    r[2] = 0x0F; // the whole d-pad
    r[3] = 0xF3; // A B X Y LB RB
    struct ds2report d = run(r, &guide);
    CHECK(d.PressureUp == 255 && d.PressureDown == 255 && d.PressureLeft == 255 && d.PressureRight == 255);
    CHECK(d.PressureCross == 255 && d.PressureCircle == 255 && d.PressureSquare == 255 && d.PressureTriangle == 255);
    CHECK(d.PressureL1 == 255 && d.PressureR1 == 255);
    CHECK(d.PressureL2 == 0 && d.PressureR2 == 0);
}

static void test_guide_is_not_a_ds2_button()
{
    uint8_t r[20];
    int guide;
    rest(r);
    r[3] = 0x04;
    struct ds2report d = run(r, &guide);
    CHECK(guide == 1);
    CHECK(held(d) == 0);
}

static void test_triggers()
{
    uint8_t r[20];
    int guide;
    rest(r);
    r[4] = XINPUT_TRIGGER_PRESSED; // at the threshold: not yet held
    r[5] = XINPUT_TRIGGER_PRESSED;
    struct ds2report d = run(r, &guide);
    CHECK(held(d) == 0);
    CHECK(d.PressureL2 == 0 && d.PressureR2 == 0);

    r[4] = XINPUT_TRIGGER_PRESSED + 1;
    r[5] = 0xFF;
    d = run(r, &guide);
    CHECK(held(d) == (DS2ButtonL2 | DS2ButtonR2));
    CHECK(d.PressureL2 == XINPUT_TRIGGER_PRESSED + 1 && d.PressureR2 == 0xFF);
}

static void test_sticks()
{
    uint8_t r[20];
    int guide;
    rest(r);
    stick(r, 6, -32768);  // LX full left
    stick(r, 8, 32767);   // LY full up (XInput: positive is up)
    stick(r, 10, 32767);  // RX full right
    stick(r, 12, -32768); // RY full down
    struct ds2report d = run(r, &guide);
    CHECK(d.LeftStickX == 0);
    CHECK(d.LeftStickY == 0); // DS2: 0 is up
    CHECK(d.RightStickX == 255);
    CHECK(d.RightStickY == 255);

    // Only the high byte counts: small values stay at the centre.
    rest(r);
    stick(r, 6, 200);
    stick(r, 8, -200);
    d = run(r, &guide);
    CHECK(d.LeftStickX == 128);
    CHECK(d.LeftStickY == 128); // -200 >> 8 is -1: one step down from 127
}

static void test_not_input_leaves_the_state()
{
    // After the LED packet the receiver echoes 01 03 02 on the IN endpoint: the 02 must not be read as Down.
    const uint8_t echo[3 + 17] = {0x01, 0x03, 0x02};
    // Any packet that does not begin 00 14 (status, a short read) is not input either.
    const uint8_t other[20] = {0x00, 0x08, 0x02, 0xFF, 0xFF, 0xFF};
    const uint8_t *packets[] = {echo, other};
    for (unsigned i = 0; i < 2; i++) {
        struct ds2report d;
        memset(&d, 0x5A, sizeof(d));
        CHECK(translate_pad_xinput(packets[i], &d) == -1);
        const uint8_t *b = (const uint8_t *)&d;
        int untouched = 1;
        for (unsigned k = 0; k < sizeof(d); k++)
            untouched &= b[k] == 0x5A;
        CHECK(untouched);
    }
}

static void test_interface_match()
{
    CHECK(XINPUT_IS_INTERFACE(0xFF, 0x5D, 0x01));  // wired Xbox 360 pad, 8BitDo Ultimate C in XInput mode
    CHECK(!XINPUT_IS_INTERFACE(0xFF, 0x5D, 0x81)); // Xbox 360 wireless receiver: another protocol
    CHECK(!XINPUT_IS_INTERFACE(0xFF, 0x47, 0xD0)); // Xbox One / Series (GIP)
    CHECK(!XINPUT_IS_INTERFACE(0x03, 0x00, 0x00)); // HID: DS3, DS4, ShanWan
}

int main()
{
    test_rest();
    test_each_button();
    test_pressure_follows_buttons();
    test_guide_is_not_a_ds2_button();
    test_triggers();
    test_sticks();
    test_not_input_leaves_the_state();
    test_interface_match();
    TEST_DONE("xinput");
}
