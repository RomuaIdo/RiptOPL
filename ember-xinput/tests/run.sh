#!/bin/sh
# emberpad's logic on the host, with ASan/UBSan. The IOP headers are replaced by one small stub.
set -e
cd "$(dirname "$0")"
rm -rf out && mkdir -p out/inc
cat > out/inc/iopstub.h <<'S'
#ifndef IOPSTUB_H
#define IOPSTUB_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t s16; typedef int32_t s32; typedef int8_t s8;
#define IRX_ID(n, a, b) extern int irx_id_unused
#define MODULE_RESIDENT_END 0
#define MODULE_NO_RESIDENT_END 1
struct irx_export_table { int x; };
typedef uintptr_t uiptr;
struct irx_import_table { u32 magic; struct irx_import_table *next; u16 version, mode; char name[8]; void *stubs[0]; };
typedef struct { void *prev, *caller; unsigned short version, flags; char name[8]; } __attribute__((aligned(16))) iop_library_t;
void FlushIcache(void);
int RegisterLibraryEntries(struct irx_export_table *);
int ReleaseLibraryEntries(struct irx_export_table *);
int SetRebootTimeLibraryHandlingMode(struct irx_export_table *, int);
int CpuSuspendIntr(int *);
int CpuResumeIntr(int);
int DelayThread(int);
#endif
S
for h in types tamtypes irx ioman intrman loadcore sifcmd sifman sysclib sysmem thbase thsemap dmacman xloadcore; do
  echo '#include "iopstub.h"' > out/inc/$h.h
done
${CC:-gcc} -std=gnu11 -g -O1 -ffunction-sections -Wl,--gc-sections -Wall -Wno-unused-function -fno-builtin-printf -fsanitize=address,undefined -DUSB -DEMBERPAD_HOST_TEST \
  -Iout/inc -I../../include -I../../modules/pademu -I../../modules/usb/usbd-ra/include \
  -D_start=emberpad_start test_emberpad.c ../../modules/pademu/sys_utils.c -o out/test
ASAN_OPTIONS=detect_leaks=0 ./out/test
