// Port 2257: the packed NRO's first bytes, and the ways in and out of its loader (loader.c).
    .section .text.start, "ax", %progbits
    .global _start
    .type _start, %function
_start:
    b       rex_pack_enter
    .word   0                                   // no MOD0: nothing here is relocated
    .ascii  "HOMEBREW"
    .ascii  "NRO0"
    .word   0
    // 0x18: loader.ld writes the size and the three segments here (pack_nro.py adds the pack to the size and to the third one), and no bss: the
    // pack is the image's last page, and the memory behind it is the heap's.

    .section .text.enter, "ax", %progbits
    .zero   0x20                                // 0x40: the program's build id (pack_nro.py)
    .zero   0x20
    .zero   0x50                                // 0x80: RexPackParams, loader.h (pack_nro.py)

// hbloader: x0 its environment, x1 = -1. No loader (an emulator): x0 = 0, x1 the thread's handle.
// A fault: x0 its kind, x1 its context: hbloader hands them to the NRO's first instruction, and so on to the program's.
    .global rex_pack_enter
    .hidden rex_pack_enter
rex_pack_enter:
    cmp     x0, #0
    ccmn    x1, #1, #4, ne
    b.eq    .Lboot
    adrp    x7, rex_pack_program
    ldr     x7, [x7, #:lo12:rex_pack_program]
    cbz     x7, 1f
    br      x7
1:  mov     w0, #0xF801                         // no program yet: not handled (svcReturnFromException)
    svc     #0x28
    b       1b
.Lboot:
    mov     x2, x30
    mov     x3, sp
    b       RexPackBoot

// void RexPackGo(u64 x0, u64 x1, u64 to, u64 sp, u64 lr): into the program.
    .global RexPackGo
    .type RexPackGo, %function
RexPackGo:
    mov     sp, x3
    mov     x30, x4
    br      x2

// The program's way back to hbloader (libnx's __nx_exit: x0 the result, the stack as it was at the program's start).
    .global RexPackReturn
    .type RexPackReturn, %function
RexPackReturn:
    b       RexPackComeBack

// void RexPackLeave(u64 result, u64 lr, u64 sp)
    .global RexPackLeave
    .type RexPackLeave, %function
RexPackLeave:
    mov     sp, x2
    mov     x30, x1
    ret

    .global RexPackImage
    .type RexPackImage, %function
RexPackImage:
    adr     x0, _start
    ret
    .section .note.GNU-stack, "", %progbits
