EE_BIN = ember-xinput.elf
EE_OBJS = main.o irx.o
EE_LIBS = -lpatches -ldebug
EE_CFLAGS += -Wall -Wextra -Os
EE_LINKFILE = linkfile.high

all: $(EE_BIN)
	$(EE_STRIP) --strip-all $(EE_BIN)

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal

irx.o: ../iop/emberpad.irx ../../modules/usb/usbd-ra/usbd_mini.irx

# The SDK's own link script, 15 MB higher: ember.elf is loaded at 1 MB while this still runs.
$(EE_BIN): linkfile.high
linkfile.high: $(PS2SDK)/ee/startup/linkfile
	sed 's/0x0*100000\b/0x01000000/' $< > $@
	grep -q 0x01000000 $@

clean:
	rm -f $(EE_BIN) $(EE_OBJS) linkfile.high
