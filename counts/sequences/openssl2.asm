bits 64

mov    rsi, rax
mov    edi, eax
mov    r9d, edx
mov    r13d, eax
shr    rsi, 0x20
mov    r14, rdx
shr    r9d, 0x18
mov    ecx, eax
mov    qword [rsp - 0x30], rsi
mov    rsi, rdx
shr    edi, 0x18
vmovd  xmm3, r9d
shr    rsi, 0x38
shr    r14, 0x20
vmovd  xmm2, edi
add    r10, 0x10
mov    r12, rsi
mov    rsi, rdx
shr    r13d, 0x10
shr    rsi, 0x30
vmovd  xmm0, r12d
vpinsrb xmm2, xmm2, r13d, 0x1
mov    r15, rsi
mov    rsi, rdx
shr    rsi, 0x28
vpinsrb xmm0, xmm0, r15d, 0x1
mov    rbp, rsi
mov    esi, edx
shr    esi, 0x10
vmovd  xmm7, ebp
mov    dword [rsp - 0x28], esi
mov    esi, edx
vpinsrb xmm7, xmm7, r14d, 0x1
vpinsrb xmm3, xmm3, byte [rsp - 0x28], 0x1
shr    esi, 0x8
vpunpcklwd xmm0, xmm0, xmm7
mov    dword [rsp - 0x24], esi
mov    rsi, rax
shr    rsi, 0x38
mov    qword [rsp - 0x20], rsi
mov    rsi, rax
shr    rsi, 0x30
vmovd  xmm6, dword [rsp - 0x24]
mov    qword [rsp - 0x18], rsi
mov    rsi, rax
vpinsrb xmm6, xmm6, edx, 0x1
shr    rsi, 0x28
vmovd  xmm1, dword [rsp - 0x20]
vpunpcklwd xmm3, xmm3, xmm6
mov    r8, rsi
mov    esi, eax
vpinsrb xmm1, xmm1, byte [rsp - 0x18], 0x1
shr    esi, 0x8
vmovd  xmm5, r8d
vpinsrb xmm5, xmm5, byte [rsp - 0x30], 0x1
vmovd  xmm4, esi
vpunpckldq xmm0, xmm0, xmm3
vpinsrb xmm4, xmm4, eax, 0x1
vpunpcklwd xmm1, xmm1, xmm5
mov    rax, qword [rsp - 0x10]
vpunpcklwd xmm2, xmm2, xmm4
vpunpckldq xmm1, xmm1, xmm2
vpunpcklqdq xmm0, xmm0, xmm1
vmovdqu [r11], xmm0
cmp    r10, rax
jne    0xbeef
