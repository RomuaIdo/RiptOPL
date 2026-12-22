    .macro irx name, file
    .balign 64
    .globl \name
\name:
    .incbin "\file"
    .globl \name\()_end
\name\()_end:
    .balign 64
    .endm

    .data
    irx usbd_irx, "../../modules/usb/usbd-ra/usbd_mini.irx"
    irx emberpad_irx, "../iop/emberpad.irx"
