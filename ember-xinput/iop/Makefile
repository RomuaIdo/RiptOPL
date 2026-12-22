# emberpad.irx: see emberpad.c. The USB driver and the helpers are PADEMU's, used as they are.
IOP_BIN = emberpad.irx
IOP_OBJS = emberpad.o ds34usb.o ds34common.o sys_utils.o imports.o exports.o
IOP_CFLAGS += -DUSB
IOP_INCS += -I../../include/ -I../../modules/pademu/ -I./

include $(PS2SDK)/Defs.make
include ../../modules/Rules.bin.make
include $(PS2SDK)/samples/Makefile.iopglobal

$(IOP_OBJS_DIR)%.o: ../../modules/pademu/%.c
	@mkdir -p $(IOP_OBJS_DIR)
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
