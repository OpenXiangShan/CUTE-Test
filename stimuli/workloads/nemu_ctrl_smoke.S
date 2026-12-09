# nemu-ctrl smoke workload at RESET_VECTOR 0x80000000.
# AME ops are .word (opcode 0101011). Layout matches NEMU isa-def.h.
# Flat image: code at 0x0, A at 0x1000, B at 0x2000, C at 0x4000.

        .option norvc
        .section .text
        .globl _start
_start:
        li      t0, 3                   # MTYPECODE_UINT8
        .word   0x4202802b             # msetcfg m0, t0
        li      t0, 3
        .word   0x420280ab             # msetcfg m1, t0
        li      t0, 4                   # MTYPECODE_INT32
        .word   0x4202822b             # msetcfg m4, t0

        .word   0x0000002b             # minit

        li      t0, 8
        .word   0x2202802b             # msettilem t0
        li      t0, 64
        .word   0x1202802b             # msettilek t0
        li      t0, 128
        .word   0x3202802b             # msettilen t0

        li      a0, 0x80001000
        li      a1, 64
        .word   0x00b5102b             # mla m0, a0, a1

        li      a0, 0x80002000
        li      a1, 64
        .word   0x10b510ab             # mlb m1, a0, a1

        .word   0x0000322b             # mzero m4

        .word   0x0010222b             # mmacc m4, m0, m1

        li      a0, 0x80004000
        li      a1, 512
        .word   0x22b5122b             # msc m4, a0, a1

        .word   0x9030402b             # mrelease tok3

        li      a0, 0
        .word   0x0005006b             # nemu_trap a0=0

1:
        .skip   0x1000 - (1b - _start)
a_data:
        .rept 64
        .byte 1, 2, 3, 4, 5, 6, 1, 2
        .endr

2:
        .skip   0x2000 - (2b - _start)
b_data:
        .rept 1024
        .byte 7, 8, 9, 10, 11, 12, 0, 0
        .endr

3:
        .skip   0x4000 - (3b - _start)
c_data:
        .space 4096
