%ifdef CONFIG
{
  "RegData": {
    "RAX": "0x13579BE02468ACE1",
    "RBX": "0x0000000000000001",
    "RCX": "0x0000000000000001",
    "RDX": "0x6CA8641FDB975320",
    "RSI": "0x0000000000000000",
    "RDI": "0x0000000000000000",
    "R8": "0x00000000B72EA63E",
    "R9": "0x26AF37C048D159C0",
    "R10": "0xFEDCBA987654320F",
    "R11": "0x00000000FFFFFFFF",
    "R12": "0x0000000000000000",
    "R13": "0x0000000013579BE1",
    "R14": "0xFFFFFFFFFFFFFFF6",
    "R15": "0x00000000EDCBA999"
  }
}
%endif
bits 64

mov rax, 0xfffffffffffffffe
mov rbx, 0x1
mov rcx, 0x8000000000000000
mov rdx, 0x7fffffffffffffff
mov r8, 0xffffffffffffffff
mov r9, 0x123456789abcdef0
mov r10, 0xfedcba9876543210
mov r11, 0xffffffff
mov r12, 0x80000000
mov r13, 0
mov r14, 0
mov r15, 0
mov rsi, 0xf0f0f0f0ffffffff
mov rdi, 0

stc
adc rax, rbx
adc rcx, rcx
adc rdx, 0
adc r8, 1
adc r13, 0
sbb r9, r10
sbb r10, 0
sbb r14, 5
sbb rbx, -1
push r9
adc rax, qword [rsp]
sbb rdx, qword [rsp]
adc r13d, dword [rsp + 4]
sbb r15d, dword [rsp]
pop r9
add r9, r9
adc r14, r14
add r10, r8
adc r15, 0x12345678
add r11d, r12d
adc r12d, r12d
sbb r11d, 0x7fffffff
adc r13d, r11d
add esi, 1
adc esi, 0
sbb esi, esi
add rsi, rsi
sbb rcx, rsi
add r12d, -1
adc r15d, 0
sub r8, 1
sbb r8, r9
sbb r8d, 0
adc edi, 0
xor ebp, ebp

hlt
