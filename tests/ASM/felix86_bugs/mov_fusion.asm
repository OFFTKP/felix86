%ifdef CONFIG
{
  "RegData": {
    "RAX": "0x0000000080000001",
    "RBX": "0x0000000000010000",
    "RCX": "0x00000000C0000000",
    "RDX": "0x0000000000000002",
    "RDI": "0x000000007FFFFFFE",
    "R8":  "0x0000000080000000",
    "R9":  "0x0000000000000001",
    "R10": "0x0000000080000003",
    "R11": "0xFFFFFFFFFFFFFFFE",
    "R12": "0x0000000000000002",
    "R13": "0x000000007FFFFFFF",
    "R14": "0x0000000000000001"
  }
}
%endif
bits 64

mov r15, 0xffffffff80000001

mov eax, r15d
shr eax, 32
mov ebx, r15d
shr ebx, 15
mov ecx, r15d
sar ecx, 1
mov edx, r15d
shl edx, 1
mov edi, r15d
not edi

mov r8d, r15d
sub r8d, 1
mov r9d, r15d
and r9d, 0xff
mov r10d, r15d
or r10d, edx
mov r11, r9
xor r11, -1

mov r12d, r15d
add r12d, r12d
mov r13d, r15d
neg r13d

mov r14d, r15d
add r14d, r14d
setc r14b
hlt
