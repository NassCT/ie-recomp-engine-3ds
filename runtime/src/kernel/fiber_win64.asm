; The fiber switch for MSVC (x64 has no inline assembly there): the same code and frame as the
; Windows part of fiber.cpp. Saved frame, from the stack pointer up (232 bytes, then the return
; address):
;   0..159  xmm6-xmm15     160 MXCSR     164 x87 control word
;   168 r15  176 r14  184 r13  192 r12  200 rsi  208 rdi  216 rbx  224 rbp
;
; Copyright (c) 2026 NassCT. MIT license.

EXTERN clockwork_fiber_main:PROC

.code

; void clockwork_fiber_swap(void **save_sp, void *load_sp)
clockwork_fiber_swap PROC
    sub rsp, 232
    mov qword ptr [rsp+224], rbp
    mov qword ptr [rsp+216], rbx
    mov qword ptr [rsp+208], rdi
    mov qword ptr [rsp+200], rsi
    mov qword ptr [rsp+192], r12
    mov qword ptr [rsp+184], r13
    mov qword ptr [rsp+176], r14
    mov qword ptr [rsp+168], r15
    fnstcw word ptr [rsp+164]
    stmxcsr dword ptr [rsp+160]
    movdqu xmmword ptr [rsp+144], xmm15
    movdqu xmmword ptr [rsp+128], xmm14
    movdqu xmmword ptr [rsp+112], xmm13
    movdqu xmmword ptr [rsp+96], xmm12
    movdqu xmmword ptr [rsp+80], xmm11
    movdqu xmmword ptr [rsp+64], xmm10
    movdqu xmmword ptr [rsp+48], xmm9
    movdqu xmmword ptr [rsp+32], xmm8
    movdqu xmmword ptr [rsp+16], xmm7
    movdqu xmmword ptr [rsp+0], xmm6
    mov qword ptr [rcx], rsp

    mov rsp, rdx
    movdqu xmm6, xmmword ptr [rsp+0]
    movdqu xmm7, xmmword ptr [rsp+16]
    movdqu xmm8, xmmword ptr [rsp+32]
    movdqu xmm9, xmmword ptr [rsp+48]
    movdqu xmm10, xmmword ptr [rsp+64]
    movdqu xmm11, xmmword ptr [rsp+80]
    movdqu xmm12, xmmword ptr [rsp+96]
    movdqu xmm13, xmmword ptr [rsp+112]
    movdqu xmm14, xmmword ptr [rsp+128]
    movdqu xmm15, xmmword ptr [rsp+144]
    ldmxcsr dword ptr [rsp+160]
    fldcw word ptr [rsp+164]
    mov r15, qword ptr [rsp+168]
    mov r14, qword ptr [rsp+176]
    mov r13, qword ptr [rsp+184]
    mov r12, qword ptr [rsp+192]
    mov rsi, qword ptr [rsp+200]
    mov rdi, qword ptr [rsp+208]
    mov rbx, qword ptr [rsp+216]
    mov rbp, qword ptr [rsp+224]
    add rsp, 232
    ret
clockwork_fiber_swap ENDP

; first code of a new fiber: its Fiber is in rbx
clockwork_fiber_start PROC
    mov rcx, rbx
    sub rsp, 32
    call clockwork_fiber_main
    int 3
clockwork_fiber_start ENDP

END
