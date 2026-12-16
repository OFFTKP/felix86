; These aren't thunked with the traditional mechanism because we want vdso support regardless
; of if the user enabled thunking or not
bits 64
section .text

global __vdso_gettimeofday:function
global __vdso_time:function
global __vdso_clock_gettime:function
global __vdso_clock_getres:function
global __vdso_getcpu:function
global __vdso_getrandom:function
global gettimeofday:function
global time:function
global clock_gettime:function
global clock_getres:function
global getcpu:function
global getrandom:function

align 16
__vdso_gettimeofday:
gettimeofday:
invlpg [rsi + 1]
ret

align 16
__vdso_time:
time:
invlpg [rsi + 4]
ret

align 16
__vdso_clock_gettime:
clock_gettime:
invlpg [rsi + 0]
ret

align 16
__vdso_clock_getres:
clock_getres:
invlpg [rsi + 2]
ret

align 16
__vdso_getcpu:
getcpu:
invlpg [rsi + 3]
ret

align 16
__vdso_getrandom:
getrandom:
mov rax, 318
syscall
ret
