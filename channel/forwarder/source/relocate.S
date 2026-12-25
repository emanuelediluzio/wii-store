/* Copied to MEM2 before shutdown. No stack, globals or external calls.
 * r3 points to the staged DOL. The caller validates every MEM1 range. */
.text
.balign 32
.global relocate_begin
.global relocate_end
relocate_begin:
    lwz 4,216(3)
    lwz 5,220(3)
    li 6,0
    cmpwi 5,0
    beq sections
    mtctr 5
zero:
    stb 6,0(4)
    addi 4,4,1
    bdnz zero
sections:
    li 7,0
next:
    add 8,3,7
    lwz 5,144(8)
    cmpwi 5,0
    beq skip
    lwz 4,72(8)
    lwz 9,0(8)
    add 9,9,3
    mr 10,4
    mtctr 5
copy_byte:
    lbz 6,0(9)
    stb 6,0(4)
    addi 9,9,1
    addi 4,4,1
    bdnz copy_byte
    clrrwi 10,10,5
flush:
    dcbf 0,10
    sync
    icbi 0,10
    addi 10,10,32
    cmplw 10,4
    blt flush
skip:
    addi 7,7,4
    cmpwi 7,72
    blt next
    sync
    isync
    lwz 12,224(3)
    mtctr 12
    bctr
relocate_end:
