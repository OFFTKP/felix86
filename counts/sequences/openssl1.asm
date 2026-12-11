bits 64

mov    r13, qword [r9 + 0x18]
mov    rdx, rax
mov    rax, rcx
adc    rdx, 0x0
xor    r15d, r15d
mov    esi, r13d
shr    r13, 0x20
imul   rax, r13
imul   r14, rsi
imul   r13, r8
imul   rsi, rcx
add    rsi, r13
mov    r13, rsi
setb   r15b
shl    rsi, 0x20
shr    r13, 0x20
shl    r15, 0x20
add    r13, rax
add    r14, rsi
adc    r13, r15
add    rdx, r14
mov    rax, r13
adc    rax, 0x0
add    rdx, qword [rdi + 0x18]
adc    rax, 0x0
mov    qword [rdi + 0x18], rdx
add    rdi, 0x20
add    r9, 0x20
cmp    rdi, r11
jne    0xbeef
