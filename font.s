/* puts unifont.bin into the app as it is */
    .section .rodata
    .balign 4
    .global unifont
unifont:
    .incbin "unifont.bin"
