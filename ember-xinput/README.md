# ember-xinput

Starts [Ember](https://github.com/Gageformer/Ember/releases), the PS1 emulator by **Gageformer**, with USB pads:
Xbox 360 style (XInput) pads such as the 8BitDo Ultimate C 2.4G, and the DS3/DS4 pads RiptOPL's PADEMU knows.
It is not part of Ember, and Ember is not included, changed or patched. Get it from its release page.

Put `ember-xinput.elf` beside `ember.elf` and start it instead, with the same arguments:

    ata:/Ember/ember-xinput.elf "Crash Bandicoot (USA)"

It loads a USB host driver and `emberpad.irx`, then runs `ember.elf`. Ember keeps its launcher's IOP modules and reads
its pads with the console's own PADMAN (often one the launcher before had already loaded, as OSDMenu's MBR does), so `emberpad` answers PADMAN's polls the way PADEMU does in OPL's games.

- First USB pad: port 1. Second: port 2. A port without a USB pad reads its wired pad as usual.
- The guide (home) button is ANALOG.
- Starting takes up to 1.5 s longer without a USB pad, 4.5 s with the 8BitDo receiver plugged in and its pad off.

Build with the ps2dev toolchain: `make`. Host tests: `make test`. **NOT TESTED on hardware.**
