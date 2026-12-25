/*
 * Entry for the channel build only. The Homebrew Channel starts a .dol in
 * virtual mode, but a title booted from NAND starts in real mode at physical
 * 0x3400: set up the memory mapping, then jump to libogc's normal entry.
 */
#ifdef WRP_CHANNEL

    .section .stub, "ax", @progbits
    .extern __app_start
    .globl wrp_nand_entry
    .align 2

.macro set reg, value
    lis   \reg, (\value)@h
    ori   \reg, \reg, (\value)@l
.endm

.macro bat upper_spr, upper, lower
    set   3, \lower
    set   4, \upper
    mtspr \upper_spr + 1, 3
    mtspr \upper_spr, 4
    isync
.endm

wrp_nand_entry:
    set   3, 0x00110c64             /* HID0: caches off and invalidated */
    mtspr 1008, 3
    isync
    li    4, 0x2000                 /* MSR: FPU on, translation off */
    mtmsr 4
    ori   3, 3, 0xc000              /* caches on */
    mtspr 1008, 3
    isync

    li    0, 0                      /* invalidate all BATs */
    .irp  spr, 528,530,532,534,536,538,540,542,560,562,564,566,568,570,572,574
    mtspr \spr, 0
    .endr
    isync
    lis   0, 0x8000                 /* segment registers */
    .irp  sr, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    mtsr  \sr, 0
    .endr
    isync

    bat   528, 0x80001fff, 0x00000002   /* IBAT0: MEM1 cached */
    bat   536, 0x80001fff, 0x00000002   /* DBAT0 */
    bat   560, 0x90001fff, 0x10000002   /* IBAT4: MEM2 cached */
    bat   568, 0x90001fff, 0x10000002   /* DBAT4 */
    bat   538, 0xc0001fff, 0x0000002a   /* DBAT1: MEM1 uncached, I/O */
    bat   570, 0xd0001fff, 0x1000002a   /* DBAT5: MEM2 uncached */
    set   3, 0x82000000                 /* HID4: enable BATs 4-7 */
    mtspr 1011, 3
    isync

    set   3, __app_start
    mtsrr0 3
    mfmsr 3
    ori   3, 3, 0x30                /* MSR: translation on */
    mtsrr1 3
    rfi

#endif
