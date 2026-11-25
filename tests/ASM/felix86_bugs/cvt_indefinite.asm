%ifdef CONFIG
{
  "HostFeatures": ["AVX"],
  "RegData": {
    "RCX": "0xd68"
  }
}
%endif
bits 64

%macro T 3
mov esi, ((%3 - $$) << 16) | (%2 - $$)
call %1
%endmacro

mov rbx, 0xDEADBEEFCAFEBABE
xor ecx, ecx

ldmxcsr [rel mxcsr_rne]
T cvtss2si_r32, f32_3FC00000, r32_00000002 ; ecx 0
T cvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 1
T cvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2
T cvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 3
T cvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 4
T cvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 5
T cvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 6
T cvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 7
T cvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 8
T cvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 9
T cvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 10
T cvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 11
T cvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 12
T cvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 13
T cvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 14
T cvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 15
T cvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 16
T cvtss2si_r64, f32_3FC00000, r32_00000002 ; ecx 17
T cvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 18
T cvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 19
T cvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 20
T cvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 21
T cvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 22
T cvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 23
T cvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 24
T cvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 25
T cvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 26
T cvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 27
T cvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 28
T cvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 29
T cvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 30
T cvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 31
T cvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 32
T cvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 33
T cvtsd2si_r32, f64_3FF8000000000000, r32_00000002 ; ecx 34
T cvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 35
T cvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 36
T cvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 37
T cvtsd2si_r32, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 38
T cvtsd2si_r32, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 39
T cvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 40
T cvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 41
T cvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 42
T cvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 43
T cvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 44
T cvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 45
T cvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 46
T cvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 47
T cvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 48
T cvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 49
T cvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 50
T cvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 51
T cvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 52
T cvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 53
T cvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 54
T cvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 55
T cvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 56
T cvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 57
T cvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 58
T cvtsd2si_r64, f64_3FF8000000000000, r32_00000002 ; ecx 59
T cvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 60
T cvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 61
T cvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 62
T cvtsd2si_r64, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 63
T cvtsd2si_r64, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 64
T cvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 65
T cvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 66
T cvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 67
T cvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 68
T cvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 69
T cvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF7FFFFFFF ; ecx 70
T cvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF7FFFFFFF ; ecx 71
T cvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 72
T cvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 73
T cvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 74
T cvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 75
T cvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 76
T cvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 77
T cvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 78
T cvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 79
T cvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 80
T cvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 81
T cvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 82
T cvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 83
T cvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 84
T cvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 85
T cvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 86
T cvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 87
T cvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 88
T cvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 89
T cvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 90
T cvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 91
T cvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 92
T cvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 93
T cvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 94
T cvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 95
T cvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 96
T cvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 97
T cvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 98
T cvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 99
T cvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 100
T cvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 101
T cvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 102
T cvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 103
T cvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 104
T cvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 105
T cvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 106
T cvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 107
T cvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 108
T cvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 109
T cvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 110
T cvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 111
T cvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 112
T cvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 113
T cvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 114
T cvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 115
T cvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 116
T cvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 117
T cvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 118
T cvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 119
T cvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 120
T cvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 121
T cvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 122
T cvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 123
T cvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 124
T cvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 125
T cvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 126
T cvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 127
T cvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 128
T cvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 129
T cvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 130
T cvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 131
T cvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 132
T cvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 133
T cvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 134
T cvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 135
T cvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 136
T cvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 137
T cvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 138
T cvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 139
T cvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 140
T cvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 141
T cvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 142
T cvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 143
T cvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 144
T cvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 145
T cvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 146
T cvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 147
T cvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 148
T cvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 149
T cvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 150
T cvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 151
T cvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 152
T cvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 153
T cvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 154
T cvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 155
T cvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 156
T cvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 157
T cvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 158
T cvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 159
T cvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 160
T cvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 161
T cvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 162
T cvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 163
T cvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 164
T cvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 165
T cvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 166
T cvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 167
T vcvtss2si_r32, f32_3FC00000, r32_00000002 ; ecx 168
T vcvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 169
T vcvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 170
T vcvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 171
T vcvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 172
T vcvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 173
T vcvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 174
T vcvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 175
T vcvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 176
T vcvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 177
T vcvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 178
T vcvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 179
T vcvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 180
T vcvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 181
T vcvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 182
T vcvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 183
T vcvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 184
T vcvtss2si_r64, f32_3FC00000, r32_00000002 ; ecx 185
T vcvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 186
T vcvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 187
T vcvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 188
T vcvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 189
T vcvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 190
T vcvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 191
T vcvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 192
T vcvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 193
T vcvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 194
T vcvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 195
T vcvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 196
T vcvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 197
T vcvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 198
T vcvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 199
T vcvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 200
T vcvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 201
T vcvtsd2si_r32, f64_3FF8000000000000, r32_00000002 ; ecx 202
T vcvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 203
T vcvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 204
T vcvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 205
T vcvtsd2si_r32, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 206
T vcvtsd2si_r32, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 207
T vcvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 208
T vcvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 209
T vcvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 210
T vcvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 211
T vcvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 212
T vcvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 213
T vcvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 214
T vcvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 215
T vcvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 216
T vcvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 217
T vcvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 218
T vcvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 219
T vcvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 220
T vcvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 221
T vcvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 222
T vcvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 223
T vcvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 224
T vcvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 225
T vcvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 226
T vcvtsd2si_r64, f64_3FF8000000000000, r32_00000002 ; ecx 227
T vcvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 228
T vcvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 229
T vcvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 230
T vcvtsd2si_r64, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 231
T vcvtsd2si_r64, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 232
T vcvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 233
T vcvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 234
T vcvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 235
T vcvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 236
T vcvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 237
T vcvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF7FFFFFFF ; ecx 238
T vcvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF7FFFFFFF ; ecx 239
T vcvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 240
T vcvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 241
T vcvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 242
T vcvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 243
T vcvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 244
T vcvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 245
T vcvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 246
T vcvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 247
T vcvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 248
T vcvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 249
T vcvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 250
T vcvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 251
T vcvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 252
T vcvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 253
T vcvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 254
T vcvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 255
T vcvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 256
T vcvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 257
T vcvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 258
T vcvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 259
T vcvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 260
T vcvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 261
T vcvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 262
T vcvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 263
T vcvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 264
T vcvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 265
T vcvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 266
T vcvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 267
T vcvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 268
T vcvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 269
T vcvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 270
T vcvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 271
T vcvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 272
T vcvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 273
T vcvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 274
T vcvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 275
T vcvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 276
T vcvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 277
T vcvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 278
T vcvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 279
T vcvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 280
T vcvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 281
T vcvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 282
T vcvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 283
T vcvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 284
T vcvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 285
T vcvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 286
T vcvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 287
T vcvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 288
T vcvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 289
T vcvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 290
T vcvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 291
T vcvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 292
T vcvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 293
T vcvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 294
T vcvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 295
T vcvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 296
T vcvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 297
T vcvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 298
T vcvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 299
T vcvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 300
T vcvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 301
T vcvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 302
T vcvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 303
T vcvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 304
T vcvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 305
T vcvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 306
T vcvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 307
T vcvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 308
T vcvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 309
T vcvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 310
T vcvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 311
T vcvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 312
T vcvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 313
T vcvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 314
T vcvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 315
T vcvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 316
T vcvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 317
T vcvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 318
T vcvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 319
T vcvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 320
T vcvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 321
T vcvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 322
T vcvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 323
T vcvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 324
T vcvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 325
T vcvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 326
T vcvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 327
T vcvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 328
T vcvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 329
T vcvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 330
T vcvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 331
T vcvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 332
T vcvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 333
T vcvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 334
T vcvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 335
T cvtps2dq, vin_0, vexp_0 ; ecx 336
T cvtps2dq, vin_1, vexp_1 ; ecx 337
T cvtps2dq, vin_2, vexp_1 ; ecx 338
T cvtps2dq, vin_3, vexp_1 ; ecx 339
T cvtps2dq, vin_4, vexp_2 ; ecx 340
T cvtps2dq, vin_5, vexp_3 ; ecx 341
T cvtps2dq, vin_6, vexp_1 ; ecx 342
T cvtps2dq, vin_7, vexp_1 ; ecx 343
T cvtps2dq, vin_8, vexp_1 ; ecx 344
T cvtps2dq, vin_9, vexp_4 ; ecx 345
T cvttps2dq, vin_0, vexp_5 ; ecx 346
T cvttps2dq, vin_1, vexp_1 ; ecx 347
T cvttps2dq, vin_2, vexp_1 ; ecx 348
T cvttps2dq, vin_3, vexp_1 ; ecx 349
T cvttps2dq, vin_4, vexp_2 ; ecx 350
T cvttps2dq, vin_5, vexp_6 ; ecx 351
T cvttps2dq, vin_6, vexp_1 ; ecx 352
T cvttps2dq, vin_7, vexp_1 ; ecx 353
T cvttps2dq, vin_8, vexp_1 ; ecx 354
T cvttps2dq, vin_9, vexp_4 ; ecx 355
T cvtpd2dq, vin_10, vexp_7 ; ecx 356
T cvtpd2dq, vin_11, vexp_8 ; ecx 357
T cvtpd2dq, vin_12, vexp_9 ; ecx 358
T cvtpd2dq, vin_13, vexp_9 ; ecx 359
T cvtpd2dq, vin_14, vexp_9 ; ecx 360
T cvtpd2dq, vin_15, vexp_9 ; ecx 361
T cvtpd2dq, vin_16, vexp_9 ; ecx 362
T cvtpd2dq, vin_17, vexp_9 ; ecx 363
T cvtpd2dq, vin_18, vexp_9 ; ecx 364
T cvtpd2dq, vin_19, vexp_9 ; ecx 365
T cvtpd2dq, vin_20, vexp_9 ; ecx 366
T cvtpd2dq, vin_21, vexp_9 ; ecx 367
T cvtpd2dq, vin_22, vexp_10 ; ecx 368
T cvtpd2dq, vin_23, vexp_11 ; ecx 369
T cvtpd2dq, vin_24, vexp_12 ; ecx 370
T cvtpd2dq, vin_25, vexp_13 ; ecx 371
T cvtpd2dq, vin_26, vexp_9 ; ecx 372
T cvtpd2dq, vin_27, vexp_9 ; ecx 373
T cvtpd2dq, vin_28, vexp_9 ; ecx 374
T cvtpd2dq, vin_29, vexp_9 ; ecx 375
T cvtpd2dq, vin_30, vexp_9 ; ecx 376
T cvtpd2dq, vin_31, vexp_9 ; ecx 377
T cvtpd2dq, vin_32, vexp_9 ; ecx 378
T cvtpd2dq, vin_33, vexp_9 ; ecx 379
T cvtpd2dq, vin_34, vexp_9 ; ecx 380
T cvtpd2dq, vin_35, vexp_9 ; ecx 381
T cvttpd2dq, vin_10, vexp_14 ; ecx 382
T cvttpd2dq, vin_11, vexp_8 ; ecx 383
T cvttpd2dq, vin_12, vexp_8 ; ecx 384
T cvttpd2dq, vin_13, vexp_13 ; ecx 385
T cvttpd2dq, vin_14, vexp_9 ; ecx 386
T cvttpd2dq, vin_15, vexp_9 ; ecx 387
T cvttpd2dq, vin_16, vexp_9 ; ecx 388
T cvttpd2dq, vin_17, vexp_9 ; ecx 389
T cvttpd2dq, vin_18, vexp_9 ; ecx 390
T cvttpd2dq, vin_19, vexp_9 ; ecx 391
T cvttpd2dq, vin_20, vexp_9 ; ecx 392
T cvttpd2dq, vin_21, vexp_9 ; ecx 393
T cvttpd2dq, vin_22, vexp_10 ; ecx 394
T cvttpd2dq, vin_23, vexp_15 ; ecx 395
T cvttpd2dq, vin_24, vexp_12 ; ecx 396
T cvttpd2dq, vin_25, vexp_8 ; ecx 397
T cvttpd2dq, vin_26, vexp_8 ; ecx 398
T cvttpd2dq, vin_27, vexp_9 ; ecx 399
T cvttpd2dq, vin_28, vexp_9 ; ecx 400
T cvttpd2dq, vin_29, vexp_9 ; ecx 401
T cvttpd2dq, vin_30, vexp_9 ; ecx 402
T cvttpd2dq, vin_31, vexp_9 ; ecx 403
T cvttpd2dq, vin_32, vexp_9 ; ecx 404
T cvttpd2dq, vin_33, vexp_9 ; ecx 405
T cvttpd2dq, vin_34, vexp_9 ; ecx 406
T cvttpd2dq, vin_35, vexp_9 ; ecx 407
T cvtps2pi, vin_36, vexp_16 ; ecx 408
T cvtps2pi, vin_37, vexp_17 ; ecx 409
T cvtps2pi, vin_38, vexp_18 ; ecx 410
T cvtps2pi, vin_39, vexp_18 ; ecx 411
T cvtps2pi, vin_40, vexp_18 ; ecx 412
T cvtps2pi, vin_41, vexp_18 ; ecx 413
T cvtps2pi, vin_42, vexp_18 ; ecx 414
T cvtps2pi, vin_43, vexp_18 ; ecx 415
T cvtps2pi, vin_44, vexp_19 ; ecx 416
T cvtps2pi, vin_45, vexp_20 ; ecx 417
T cvtps2pi, vin_46, vexp_21 ; ecx 418
T cvtps2pi, vin_47, vexp_18 ; ecx 419
T cvtps2pi, vin_48, vexp_18 ; ecx 420
T cvtps2pi, vin_49, vexp_18 ; ecx 421
T cvtps2pi, vin_50, vexp_18 ; ecx 422
T cvtps2pi, vin_51, vexp_18 ; ecx 423
T cvtps2pi, vin_52, vexp_18 ; ecx 424
T cvtps2pi, vin_53, vexp_18 ; ecx 425
T cvttps2pi, vin_36, vexp_22 ; ecx 426
T cvttps2pi, vin_37, vexp_17 ; ecx 427
T cvttps2pi, vin_38, vexp_18 ; ecx 428
T cvttps2pi, vin_39, vexp_18 ; ecx 429
T cvttps2pi, vin_40, vexp_18 ; ecx 430
T cvttps2pi, vin_41, vexp_18 ; ecx 431
T cvttps2pi, vin_42, vexp_18 ; ecx 432
T cvttps2pi, vin_43, vexp_18 ; ecx 433
T cvttps2pi, vin_44, vexp_19 ; ecx 434
T cvttps2pi, vin_45, vexp_23 ; ecx 435
T cvttps2pi, vin_46, vexp_21 ; ecx 436
T cvttps2pi, vin_47, vexp_18 ; ecx 437
T cvttps2pi, vin_48, vexp_18 ; ecx 438
T cvttps2pi, vin_49, vexp_18 ; ecx 439
T cvttps2pi, vin_50, vexp_18 ; ecx 440
T cvttps2pi, vin_51, vexp_18 ; ecx 441
T cvttps2pi, vin_52, vexp_18 ; ecx 442
T cvttps2pi, vin_53, vexp_18 ; ecx 443
T cvtpd2pi, vin_10, vexp_16 ; ecx 444
T cvtpd2pi, vin_11, vexp_24 ; ecx 445
T cvtpd2pi, vin_12, vexp_18 ; ecx 446
T cvtpd2pi, vin_13, vexp_18 ; ecx 447
T cvtpd2pi, vin_14, vexp_18 ; ecx 448
T cvtpd2pi, vin_15, vexp_18 ; ecx 449
T cvtpd2pi, vin_16, vexp_18 ; ecx 450
T cvtpd2pi, vin_17, vexp_18 ; ecx 451
T cvtpd2pi, vin_18, vexp_18 ; ecx 452
T cvtpd2pi, vin_19, vexp_18 ; ecx 453
T cvtpd2pi, vin_20, vexp_18 ; ecx 454
T cvtpd2pi, vin_21, vexp_18 ; ecx 455
T cvtpd2pi, vin_22, vexp_19 ; ecx 456
T cvtpd2pi, vin_23, vexp_20 ; ecx 457
T cvtpd2pi, vin_24, vexp_25 ; ecx 458
T cvtpd2pi, vin_25, vexp_26 ; ecx 459
T cvtpd2pi, vin_26, vexp_18 ; ecx 460
T cvtpd2pi, vin_27, vexp_18 ; ecx 461
T cvtpd2pi, vin_28, vexp_18 ; ecx 462
T cvtpd2pi, vin_29, vexp_18 ; ecx 463
T cvtpd2pi, vin_30, vexp_18 ; ecx 464
T cvtpd2pi, vin_31, vexp_18 ; ecx 465
T cvtpd2pi, vin_32, vexp_18 ; ecx 466
T cvtpd2pi, vin_33, vexp_18 ; ecx 467
T cvtpd2pi, vin_34, vexp_18 ; ecx 468
T cvtpd2pi, vin_35, vexp_18 ; ecx 469
T cvttpd2pi, vin_10, vexp_22 ; ecx 470
T cvttpd2pi, vin_11, vexp_24 ; ecx 471
T cvttpd2pi, vin_12, vexp_24 ; ecx 472
T cvttpd2pi, vin_13, vexp_26 ; ecx 473
T cvttpd2pi, vin_14, vexp_18 ; ecx 474
T cvttpd2pi, vin_15, vexp_18 ; ecx 475
T cvttpd2pi, vin_16, vexp_18 ; ecx 476
T cvttpd2pi, vin_17, vexp_18 ; ecx 477
T cvttpd2pi, vin_18, vexp_18 ; ecx 478
T cvttpd2pi, vin_19, vexp_18 ; ecx 479
T cvttpd2pi, vin_20, vexp_18 ; ecx 480
T cvttpd2pi, vin_21, vexp_18 ; ecx 481
T cvttpd2pi, vin_22, vexp_19 ; ecx 482
T cvttpd2pi, vin_23, vexp_23 ; ecx 483
T cvttpd2pi, vin_24, vexp_25 ; ecx 484
T cvttpd2pi, vin_25, vexp_24 ; ecx 485
T cvttpd2pi, vin_26, vexp_24 ; ecx 486
T cvttpd2pi, vin_27, vexp_18 ; ecx 487
T cvttpd2pi, vin_28, vexp_18 ; ecx 488
T cvttpd2pi, vin_29, vexp_18 ; ecx 489
T cvttpd2pi, vin_30, vexp_18 ; ecx 490
T cvttpd2pi, vin_31, vexp_18 ; ecx 491
T cvttpd2pi, vin_32, vexp_18 ; ecx 492
T cvttpd2pi, vin_33, vexp_18 ; ecx 493
T cvttpd2pi, vin_34, vexp_18 ; ecx 494
T cvttpd2pi, vin_35, vexp_18 ; ecx 495
T vcvtps2dq_xmm, vin_0, vexp_0 ; ecx 496
T vcvtps2dq_xmm, vin_1, vexp_1 ; ecx 497
T vcvtps2dq_xmm, vin_2, vexp_1 ; ecx 498
T vcvtps2dq_xmm, vin_3, vexp_1 ; ecx 499
T vcvtps2dq_xmm, vin_4, vexp_2 ; ecx 500
T vcvtps2dq_xmm, vin_5, vexp_3 ; ecx 501
T vcvtps2dq_xmm, vin_6, vexp_1 ; ecx 502
T vcvtps2dq_xmm, vin_7, vexp_1 ; ecx 503
T vcvtps2dq_xmm, vin_8, vexp_1 ; ecx 504
T vcvtps2dq_xmm, vin_9, vexp_4 ; ecx 505
T vcvtps2dq_ymm, vin_54, vexp_27 ; ecx 506
T vcvtps2dq_ymm, vin_55, vexp_28 ; ecx 507
T vcvtps2dq_ymm, vin_56, vexp_29 ; ecx 508
T vcvtps2dq_ymm, vin_57, vexp_30 ; ecx 509
T vcvtps2dq_ymm, vin_58, vexp_28 ; ecx 510
T vcvtps2dq_ymm, vin_59, vexp_31 ; ecx 511
T vcvttps2dq_xmm, vin_0, vexp_5 ; ecx 512
T vcvttps2dq_xmm, vin_1, vexp_1 ; ecx 513
T vcvttps2dq_xmm, vin_2, vexp_1 ; ecx 514
T vcvttps2dq_xmm, vin_3, vexp_1 ; ecx 515
T vcvttps2dq_xmm, vin_4, vexp_2 ; ecx 516
T vcvttps2dq_xmm, vin_5, vexp_6 ; ecx 517
T vcvttps2dq_xmm, vin_6, vexp_1 ; ecx 518
T vcvttps2dq_xmm, vin_7, vexp_1 ; ecx 519
T vcvttps2dq_xmm, vin_8, vexp_1 ; ecx 520
T vcvttps2dq_xmm, vin_9, vexp_4 ; ecx 521
T vcvttps2dq_ymm, vin_54, vexp_32 ; ecx 522
T vcvttps2dq_ymm, vin_55, vexp_28 ; ecx 523
T vcvttps2dq_ymm, vin_56, vexp_29 ; ecx 524
T vcvttps2dq_ymm, vin_57, vexp_33 ; ecx 525
T vcvttps2dq_ymm, vin_58, vexp_28 ; ecx 526
T vcvttps2dq_ymm, vin_59, vexp_31 ; ecx 527
T vcvtpd2dq_xmm, vin_10, vexp_7 ; ecx 528
T vcvtpd2dq_xmm, vin_11, vexp_8 ; ecx 529
T vcvtpd2dq_xmm, vin_12, vexp_9 ; ecx 530
T vcvtpd2dq_xmm, vin_13, vexp_9 ; ecx 531
T vcvtpd2dq_xmm, vin_14, vexp_9 ; ecx 532
T vcvtpd2dq_xmm, vin_15, vexp_9 ; ecx 533
T vcvtpd2dq_xmm, vin_16, vexp_9 ; ecx 534
T vcvtpd2dq_xmm, vin_17, vexp_9 ; ecx 535
T vcvtpd2dq_xmm, vin_18, vexp_9 ; ecx 536
T vcvtpd2dq_xmm, vin_19, vexp_9 ; ecx 537
T vcvtpd2dq_xmm, vin_20, vexp_9 ; ecx 538
T vcvtpd2dq_xmm, vin_21, vexp_9 ; ecx 539
T vcvtpd2dq_xmm, vin_22, vexp_10 ; ecx 540
T vcvtpd2dq_xmm, vin_23, vexp_11 ; ecx 541
T vcvtpd2dq_xmm, vin_24, vexp_12 ; ecx 542
T vcvtpd2dq_xmm, vin_25, vexp_13 ; ecx 543
T vcvtpd2dq_xmm, vin_26, vexp_9 ; ecx 544
T vcvtpd2dq_xmm, vin_27, vexp_9 ; ecx 545
T vcvtpd2dq_xmm, vin_28, vexp_9 ; ecx 546
T vcvtpd2dq_xmm, vin_29, vexp_9 ; ecx 547
T vcvtpd2dq_xmm, vin_30, vexp_9 ; ecx 548
T vcvtpd2dq_xmm, vin_31, vexp_9 ; ecx 549
T vcvtpd2dq_xmm, vin_32, vexp_9 ; ecx 550
T vcvtpd2dq_xmm, vin_33, vexp_9 ; ecx 551
T vcvtpd2dq_xmm, vin_34, vexp_9 ; ecx 552
T vcvtpd2dq_xmm, vin_35, vexp_9 ; ecx 553
T vcvtpd2dq_ymm, vin_60, vexp_34 ; ecx 554
T vcvtpd2dq_ymm, vin_61, vexp_1 ; ecx 555
T vcvtpd2dq_ymm, vin_62, vexp_1 ; ecx 556
T vcvtpd2dq_ymm, vin_63, vexp_1 ; ecx 557
T vcvtpd2dq_ymm, vin_64, vexp_1 ; ecx 558
T vcvtpd2dq_ymm, vin_65, vexp_1 ; ecx 559
T vcvtpd2dq_ymm, vin_66, vexp_35 ; ecx 560
T vcvtpd2dq_ymm, vin_67, vexp_36 ; ecx 561
T vcvtpd2dq_ymm, vin_68, vexp_37 ; ecx 562
T vcvtpd2dq_ymm, vin_69, vexp_1 ; ecx 563
T vcvtpd2dq_ymm, vin_70, vexp_1 ; ecx 564
T vcvtpd2dq_ymm, vin_71, vexp_1 ; ecx 565
T vcvtpd2dq_ymm, vin_72, vexp_1 ; ecx 566
T vcvtpd2dq_ymm, vin_73, vexp_38 ; ecx 567
T vcvttpd2dq_xmm, vin_10, vexp_14 ; ecx 568
T vcvttpd2dq_xmm, vin_11, vexp_8 ; ecx 569
T vcvttpd2dq_xmm, vin_12, vexp_8 ; ecx 570
T vcvttpd2dq_xmm, vin_13, vexp_13 ; ecx 571
T vcvttpd2dq_xmm, vin_14, vexp_9 ; ecx 572
T vcvttpd2dq_xmm, vin_15, vexp_9 ; ecx 573
T vcvttpd2dq_xmm, vin_16, vexp_9 ; ecx 574
T vcvttpd2dq_xmm, vin_17, vexp_9 ; ecx 575
T vcvttpd2dq_xmm, vin_18, vexp_9 ; ecx 576
T vcvttpd2dq_xmm, vin_19, vexp_9 ; ecx 577
T vcvttpd2dq_xmm, vin_20, vexp_9 ; ecx 578
T vcvttpd2dq_xmm, vin_21, vexp_9 ; ecx 579
T vcvttpd2dq_xmm, vin_22, vexp_10 ; ecx 580
T vcvttpd2dq_xmm, vin_23, vexp_15 ; ecx 581
T vcvttpd2dq_xmm, vin_24, vexp_12 ; ecx 582
T vcvttpd2dq_xmm, vin_25, vexp_8 ; ecx 583
T vcvttpd2dq_xmm, vin_26, vexp_8 ; ecx 584
T vcvttpd2dq_xmm, vin_27, vexp_9 ; ecx 585
T vcvttpd2dq_xmm, vin_28, vexp_9 ; ecx 586
T vcvttpd2dq_xmm, vin_29, vexp_9 ; ecx 587
T vcvttpd2dq_xmm, vin_30, vexp_9 ; ecx 588
T vcvttpd2dq_xmm, vin_31, vexp_9 ; ecx 589
T vcvttpd2dq_xmm, vin_32, vexp_9 ; ecx 590
T vcvttpd2dq_xmm, vin_33, vexp_9 ; ecx 591
T vcvttpd2dq_xmm, vin_34, vexp_9 ; ecx 592
T vcvttpd2dq_xmm, vin_35, vexp_9 ; ecx 593
T vcvttpd2dq_ymm, vin_60, vexp_39 ; ecx 594
T vcvttpd2dq_ymm, vin_61, vexp_40 ; ecx 595
T vcvttpd2dq_ymm, vin_62, vexp_1 ; ecx 596
T vcvttpd2dq_ymm, vin_63, vexp_1 ; ecx 597
T vcvttpd2dq_ymm, vin_64, vexp_1 ; ecx 598
T vcvttpd2dq_ymm, vin_65, vexp_1 ; ecx 599
T vcvttpd2dq_ymm, vin_66, vexp_35 ; ecx 600
T vcvttpd2dq_ymm, vin_67, vexp_41 ; ecx 601
T vcvttpd2dq_ymm, vin_68, vexp_42 ; ecx 602
T vcvttpd2dq_ymm, vin_69, vexp_1 ; ecx 603
T vcvttpd2dq_ymm, vin_70, vexp_1 ; ecx 604
T vcvttpd2dq_ymm, vin_71, vexp_1 ; ecx 605
T vcvttpd2dq_ymm, vin_72, vexp_1 ; ecx 606
T vcvttpd2dq_ymm, vin_73, vexp_38 ; ecx 607
T roundss_imm0, vin_74, vexp_43 ; ecx 608
T roundss_imm0, vin_75, vexp_44 ; ecx 609
T roundss_imm0, vin_76, vexp_43 ; ecx 610
T roundss_imm0, vin_77, vexp_45 ; ecx 611
T roundss_imm0, f32_C0200000, vexp_46 ; ecx 612
T roundss_imm0, vin_78, vexp_47 ; ecx 613
T roundss_imm0, vin_79, vexp_48 ; ecx 614
T roundss_imm0, vexp_47, vexp_47 ; ecx 615
T roundss_imm0, vin_80, vin_80 ; ecx 616
T roundss_imm0, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 617
T roundss_imm0, f32_4F000000, f32_4F000000 ; ecx 618
T roundss_imm0, f32_5F000000, f32_5F000000 ; ecx 619
T roundss_imm0, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 620
T roundss_imm0, f32_7F800000, f32_7F800000 ; ecx 621
T roundss_imm0, f32_FF800000, f32_FF800000 ; ecx 622
T roundss_imm1, vin_74, vexp_49 ; ecx 623
T roundss_imm1, vin_75, vexp_44 ; ecx 624
T roundss_imm1, vin_76, vexp_49 ; ecx 625
T roundss_imm1, vin_77, vexp_45 ; ecx 626
T roundss_imm1, f32_C0200000, vexp_50 ; ecx 627
T roundss_imm1, vin_78, vexp_51 ; ecx 628
T roundss_imm1, vin_79, vexp_48 ; ecx 629
T roundss_imm1, vexp_47, vexp_47 ; ecx 630
T roundss_imm1, vin_80, vin_80 ; ecx 631
T roundss_imm1, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 632
T roundss_imm1, f32_4F000000, f32_4F000000 ; ecx 633
T roundss_imm1, f32_5F000000, f32_5F000000 ; ecx 634
T roundss_imm1, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 635
T roundss_imm1, f32_7F800000, f32_7F800000 ; ecx 636
T roundss_imm1, f32_FF800000, f32_FF800000 ; ecx 637
T roundss_imm2, vin_74, vexp_43 ; ecx 638
T roundss_imm2, vin_75, vexp_52 ; ecx 639
T roundss_imm2, vin_76, vexp_43 ; ecx 640
T roundss_imm2, vin_77, vexp_53 ; ecx 641
T roundss_imm2, f32_C0200000, vexp_46 ; ecx 642
T roundss_imm2, vin_78, vexp_47 ; ecx 643
T roundss_imm2, vin_79, vexp_54 ; ecx 644
T roundss_imm2, vexp_47, vexp_47 ; ecx 645
T roundss_imm2, vin_80, vin_80 ; ecx 646
T roundss_imm2, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 647
T roundss_imm2, f32_4F000000, f32_4F000000 ; ecx 648
T roundss_imm2, f32_5F000000, f32_5F000000 ; ecx 649
T roundss_imm2, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 650
T roundss_imm2, f32_7F800000, f32_7F800000 ; ecx 651
T roundss_imm2, f32_FF800000, f32_FF800000 ; ecx 652
T roundss_imm3, vin_74, vexp_43 ; ecx 653
T roundss_imm3, vin_75, vexp_44 ; ecx 654
T roundss_imm3, vin_76, vexp_43 ; ecx 655
T roundss_imm3, vin_77, vexp_45 ; ecx 656
T roundss_imm3, f32_C0200000, vexp_46 ; ecx 657
T roundss_imm3, vin_78, vexp_51 ; ecx 658
T roundss_imm3, vin_79, vexp_54 ; ecx 659
T roundss_imm3, vexp_47, vexp_47 ; ecx 660
T roundss_imm3, vin_80, vin_80 ; ecx 661
T roundss_imm3, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 662
T roundss_imm3, f32_4F000000, f32_4F000000 ; ecx 663
T roundss_imm3, f32_5F000000, f32_5F000000 ; ecx 664
T roundss_imm3, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 665
T roundss_imm3, f32_7F800000, f32_7F800000 ; ecx 666
T roundss_imm3, f32_FF800000, f32_FF800000 ; ecx 667
T roundss_imm4, vin_74, vexp_43 ; ecx 668
T roundss_imm4, vin_75, vexp_44 ; ecx 669
T roundss_imm4, vin_76, vexp_43 ; ecx 670
T roundss_imm4, vin_77, vexp_45 ; ecx 671
T roundss_imm4, f32_C0200000, vexp_46 ; ecx 672
T roundss_imm4, vin_78, vexp_47 ; ecx 673
T roundss_imm4, vin_79, vexp_48 ; ecx 674
T roundss_imm4, vexp_47, vexp_47 ; ecx 675
T roundss_imm4, vin_80, vin_80 ; ecx 676
T roundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 677
T roundss_imm4, f32_4F000000, f32_4F000000 ; ecx 678
T roundss_imm4, f32_5F000000, f32_5F000000 ; ecx 679
T roundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 680
T roundss_imm4, f32_7F800000, f32_7F800000 ; ecx 681
T roundss_imm4, f32_FF800000, f32_FF800000 ; ecx 682
T roundsd_imm0, vin_81, vexp_55 ; ecx 683
T roundsd_imm0, vin_82, vexp_56 ; ecx 684
T roundsd_imm0, vin_83, vexp_55 ; ecx 685
T roundsd_imm0, vin_84, vexp_57 ; ecx 686
T roundsd_imm0, f64_C004000000000000, vexp_58 ; ecx 687
T roundsd_imm0, vin_85, vexp_59 ; ecx 688
T roundsd_imm0, vin_86, vexp_60 ; ecx 689
T roundsd_imm0, vexp_59, vexp_59 ; ecx 690
T roundsd_imm0, vin_87, vin_87 ; ecx 691
T roundsd_imm0, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 692
T roundsd_imm0, f64_41E0000000000000, f64_41E0000000000000 ; ecx 693
T roundsd_imm0, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 694
T roundsd_imm0, f64_43E0000000000000, f64_43E0000000000000 ; ecx 695
T roundsd_imm0, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 696
T roundsd_imm0, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 697
T roundsd_imm0, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 698
T roundsd_imm1, vin_81, vexp_61 ; ecx 699
T roundsd_imm1, vin_82, vexp_56 ; ecx 700
T roundsd_imm1, vin_83, vexp_61 ; ecx 701
T roundsd_imm1, vin_84, vexp_57 ; ecx 702
T roundsd_imm1, f64_C004000000000000, vexp_62 ; ecx 703
T roundsd_imm1, vin_85, vexp_63 ; ecx 704
T roundsd_imm1, vin_86, vexp_60 ; ecx 705
T roundsd_imm1, vexp_59, vexp_59 ; ecx 706
T roundsd_imm1, vin_87, vin_87 ; ecx 707
T roundsd_imm1, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 708
T roundsd_imm1, f64_41E0000000000000, f64_41E0000000000000 ; ecx 709
T roundsd_imm1, f64_C1E0000000100000, f64_C1E0000000200000 ; ecx 710
T roundsd_imm1, f64_43E0000000000000, f64_43E0000000000000 ; ecx 711
T roundsd_imm1, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 712
T roundsd_imm1, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 713
T roundsd_imm1, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 714
T roundsd_imm2, vin_81, vexp_55 ; ecx 715
T roundsd_imm2, vin_82, vexp_64 ; ecx 716
T roundsd_imm2, vin_83, vexp_55 ; ecx 717
T roundsd_imm2, vin_84, vexp_65 ; ecx 718
T roundsd_imm2, f64_C004000000000000, vexp_58 ; ecx 719
T roundsd_imm2, vin_85, vexp_59 ; ecx 720
T roundsd_imm2, vin_86, vexp_66 ; ecx 721
T roundsd_imm2, vexp_59, vexp_59 ; ecx 722
T roundsd_imm2, vin_87, vin_87 ; ecx 723
T roundsd_imm2, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 724
T roundsd_imm2, f64_41E0000000000000, f64_41E0000000000000 ; ecx 725
T roundsd_imm2, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 726
T roundsd_imm2, f64_43E0000000000000, f64_43E0000000000000 ; ecx 727
T roundsd_imm2, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 728
T roundsd_imm2, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 729
T roundsd_imm2, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 730
T roundsd_imm3, vin_81, vexp_55 ; ecx 731
T roundsd_imm3, vin_82, vexp_56 ; ecx 732
T roundsd_imm3, vin_83, vexp_55 ; ecx 733
T roundsd_imm3, vin_84, vexp_57 ; ecx 734
T roundsd_imm3, f64_C004000000000000, vexp_58 ; ecx 735
T roundsd_imm3, vin_85, vexp_63 ; ecx 736
T roundsd_imm3, vin_86, vexp_66 ; ecx 737
T roundsd_imm3, vexp_59, vexp_59 ; ecx 738
T roundsd_imm3, vin_87, vin_87 ; ecx 739
T roundsd_imm3, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 740
T roundsd_imm3, f64_41E0000000000000, f64_41E0000000000000 ; ecx 741
T roundsd_imm3, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 742
T roundsd_imm3, f64_43E0000000000000, f64_43E0000000000000 ; ecx 743
T roundsd_imm3, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 744
T roundsd_imm3, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 745
T roundsd_imm3, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 746
T roundsd_imm4, vin_81, vexp_55 ; ecx 747
T roundsd_imm4, vin_82, vexp_56 ; ecx 748
T roundsd_imm4, vin_83, vexp_55 ; ecx 749
T roundsd_imm4, vin_84, vexp_57 ; ecx 750
T roundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 751
T roundsd_imm4, vin_85, vexp_59 ; ecx 752
T roundsd_imm4, vin_86, vexp_60 ; ecx 753
T roundsd_imm4, vexp_59, vexp_59 ; ecx 754
T roundsd_imm4, vin_87, vin_87 ; ecx 755
T roundsd_imm4, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 756
T roundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 757
T roundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 758
T roundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 759
T roundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 760
T roundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 761
T roundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 762
T roundps_imm0, vin_88, vexp_67 ; ecx 763
T roundps_imm0, vin_89, vexp_68 ; ecx 764
T roundps_imm0, vin_90, vin_90 ; ecx 765
T roundps_imm0, vin_91, vin_91 ; ecx 766
T roundps_imm0, vin_92, vexp_69 ; ecx 767
T roundps_imm0, vin_93, vexp_70 ; ecx 768
T roundps_imm0, vin_94, vin_94 ; ecx 769
T roundps_imm0, vin_95, vin_95 ; ecx 770
T roundps_imm1, vin_88, vexp_71 ; ecx 771
T roundps_imm1, vin_89, vexp_72 ; ecx 772
T roundps_imm1, vin_90, vin_90 ; ecx 773
T roundps_imm1, vin_91, vin_91 ; ecx 774
T roundps_imm1, vin_92, vexp_73 ; ecx 775
T roundps_imm1, vin_93, vexp_74 ; ecx 776
T roundps_imm1, vin_94, vin_94 ; ecx 777
T roundps_imm1, vin_95, vin_95 ; ecx 778
T roundps_imm2, vin_88, vexp_75 ; ecx 779
T roundps_imm2, vin_89, vexp_76 ; ecx 780
T roundps_imm2, vin_90, vin_90 ; ecx 781
T roundps_imm2, vin_91, vin_91 ; ecx 782
T roundps_imm2, vin_92, vexp_77 ; ecx 783
T roundps_imm2, vin_93, vexp_78 ; ecx 784
T roundps_imm2, vin_94, vin_94 ; ecx 785
T roundps_imm2, vin_95, vin_95 ; ecx 786
T roundps_imm3, vin_88, vexp_67 ; ecx 787
T roundps_imm3, vin_89, vexp_79 ; ecx 788
T roundps_imm3, vin_90, vin_90 ; ecx 789
T roundps_imm3, vin_91, vin_91 ; ecx 790
T roundps_imm3, vin_92, vexp_69 ; ecx 791
T roundps_imm3, vin_93, vexp_80 ; ecx 792
T roundps_imm3, vin_94, vin_94 ; ecx 793
T roundps_imm3, vin_95, vin_95 ; ecx 794
T roundps_imm4, vin_88, vexp_67 ; ecx 795
T roundps_imm4, vin_89, vexp_68 ; ecx 796
T roundps_imm4, vin_90, vin_90 ; ecx 797
T roundps_imm4, vin_91, vin_91 ; ecx 798
T roundps_imm4, vin_92, vexp_69 ; ecx 799
T roundps_imm4, vin_93, vexp_70 ; ecx 800
T roundps_imm4, vin_94, vin_94 ; ecx 801
T roundps_imm4, vin_95, vin_95 ; ecx 802
T roundpd_imm0, vin_96, vexp_55 ; ecx 803
T roundpd_imm0, vin_97, vexp_81 ; ecx 804
T roundpd_imm0, vin_98, vexp_82 ; ecx 805
T roundpd_imm0, vin_99, vexp_83 ; ecx 806
T roundpd_imm0, vin_100, vexp_84 ; ecx 807
T roundpd_imm0, vin_101, vin_27 ; ecx 808
T roundpd_imm0, vin_102, vin_102 ; ecx 809
T roundpd_imm0, vin_20, vin_20 ; ecx 810
T roundpd_imm0, vin_103, vexp_85 ; ecx 811
T roundpd_imm0, vin_104, vexp_86 ; ecx 812
T roundpd_imm0, vin_105, vexp_87 ; ecx 813
T roundpd_imm0, vin_106, vexp_88 ; ecx 814
T roundpd_imm0, vin_107, vin_107 ; ecx 815
T roundpd_imm0, vin_108, vexp_89 ; ecx 816
T roundpd_imm0, vin_109, vexp_90 ; ecx 817
T roundpd_imm0, vin_110, vin_110 ; ecx 818
T roundpd_imm0, vin_111, vin_111 ; ecx 819
T roundpd_imm1, vin_96, vexp_61 ; ecx 820
T roundpd_imm1, vin_97, vexp_91 ; ecx 821
T roundpd_imm1, vin_98, vexp_92 ; ecx 822
T roundpd_imm1, vin_99, vexp_83 ; ecx 823
T roundpd_imm1, vin_100, vexp_93 ; ecx 824
T roundpd_imm1, vin_101, vexp_94 ; ecx 825
T roundpd_imm1, vin_102, vin_102 ; ecx 826
T roundpd_imm1, vin_20, vin_20 ; ecx 827
T roundpd_imm1, vin_103, vexp_95 ; ecx 828
T roundpd_imm1, vin_104, vexp_96 ; ecx 829
T roundpd_imm1, vin_105, vexp_97 ; ecx 830
T roundpd_imm1, vin_106, vexp_98 ; ecx 831
T roundpd_imm1, vin_107, vin_107 ; ecx 832
T roundpd_imm1, vin_108, vexp_99 ; ecx 833
T roundpd_imm1, vin_109, vexp_100 ; ecx 834
T roundpd_imm1, vin_110, vin_110 ; ecx 835
T roundpd_imm1, vin_111, vin_111 ; ecx 836
T roundpd_imm2, vin_96, vexp_101 ; ecx 837
T roundpd_imm2, vin_97, vexp_102 ; ecx 838
T roundpd_imm2, vin_98, vexp_82 ; ecx 839
T roundpd_imm2, vin_99, vexp_103 ; ecx 840
T roundpd_imm2, vin_100, vexp_84 ; ecx 841
T roundpd_imm2, vin_101, vin_27 ; ecx 842
T roundpd_imm2, vin_102, vin_102 ; ecx 843
T roundpd_imm2, vin_20, vin_20 ; ecx 844
T roundpd_imm2, vin_103, vexp_85 ; ecx 845
T roundpd_imm2, vin_104, vexp_85 ; ecx 846
T roundpd_imm2, vin_105, vexp_104 ; ecx 847
T roundpd_imm2, vin_106, vexp_105 ; ecx 848
T roundpd_imm2, vin_107, vin_107 ; ecx 849
T roundpd_imm2, vin_108, vexp_89 ; ecx 850
T roundpd_imm2, vin_109, vexp_90 ; ecx 851
T roundpd_imm2, vin_110, vin_110 ; ecx 852
T roundpd_imm2, vin_111, vin_111 ; ecx 853
T roundpd_imm3, vin_96, vexp_55 ; ecx 854
T roundpd_imm3, vin_97, vexp_81 ; ecx 855
T roundpd_imm3, vin_98, vexp_106 ; ecx 856
T roundpd_imm3, vin_99, vexp_103 ; ecx 857
T roundpd_imm3, vin_100, vexp_93 ; ecx 858
T roundpd_imm3, vin_101, vin_27 ; ecx 859
T roundpd_imm3, vin_102, vin_102 ; ecx 860
T roundpd_imm3, vin_20, vin_20 ; ecx 861
T roundpd_imm3, vin_103, vexp_85 ; ecx 862
T roundpd_imm3, vin_104, vexp_86 ; ecx 863
T roundpd_imm3, vin_105, vexp_87 ; ecx 864
T roundpd_imm3, vin_106, vexp_107 ; ecx 865
T roundpd_imm3, vin_107, vin_107 ; ecx 866
T roundpd_imm3, vin_108, vexp_99 ; ecx 867
T roundpd_imm3, vin_109, vexp_90 ; ecx 868
T roundpd_imm3, vin_110, vin_110 ; ecx 869
T roundpd_imm3, vin_111, vin_111 ; ecx 870
T roundpd_imm4, vin_96, vexp_55 ; ecx 871
T roundpd_imm4, vin_97, vexp_81 ; ecx 872
T roundpd_imm4, vin_98, vexp_82 ; ecx 873
T roundpd_imm4, vin_99, vexp_83 ; ecx 874
T roundpd_imm4, vin_100, vexp_84 ; ecx 875
T roundpd_imm4, vin_101, vin_27 ; ecx 876
T roundpd_imm4, vin_102, vin_102 ; ecx 877
T roundpd_imm4, vin_20, vin_20 ; ecx 878
T roundpd_imm4, vin_103, vexp_85 ; ecx 879
T roundpd_imm4, vin_104, vexp_86 ; ecx 880
T roundpd_imm4, vin_105, vexp_87 ; ecx 881
T roundpd_imm4, vin_106, vexp_88 ; ecx 882
T roundpd_imm4, vin_107, vin_107 ; ecx 883
T roundpd_imm4, vin_108, vexp_89 ; ecx 884
T roundpd_imm4, vin_109, vexp_90 ; ecx 885
T roundpd_imm4, vin_110, vin_110 ; ecx 886
T roundpd_imm4, vin_111, vin_111 ; ecx 887
T vroundss_imm0, vin_74, vexp_43 ; ecx 888
T vroundss_imm0, vin_75, vexp_44 ; ecx 889
T vroundss_imm0, vin_76, vexp_43 ; ecx 890
T vroundss_imm0, vin_77, vexp_45 ; ecx 891
T vroundss_imm0, f32_C0200000, vexp_46 ; ecx 892
T vroundss_imm0, vin_78, vexp_47 ; ecx 893
T vroundss_imm0, vin_79, vexp_48 ; ecx 894
T vroundss_imm0, vexp_47, vexp_47 ; ecx 895
T vroundss_imm0, vin_80, vin_80 ; ecx 896
T vroundss_imm0, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 897
T vroundss_imm0, f32_4F000000, f32_4F000000 ; ecx 898
T vroundss_imm0, f32_5F000000, f32_5F000000 ; ecx 899
T vroundss_imm0, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 900
T vroundss_imm0, f32_7F800000, f32_7F800000 ; ecx 901
T vroundss_imm0, f32_FF800000, f32_FF800000 ; ecx 902
T vroundss_imm1, vin_74, vexp_49 ; ecx 903
T vroundss_imm1, vin_75, vexp_44 ; ecx 904
T vroundss_imm1, vin_76, vexp_49 ; ecx 905
T vroundss_imm1, vin_77, vexp_45 ; ecx 906
T vroundss_imm1, f32_C0200000, vexp_50 ; ecx 907
T vroundss_imm1, vin_78, vexp_51 ; ecx 908
T vroundss_imm1, vin_79, vexp_48 ; ecx 909
T vroundss_imm1, vexp_47, vexp_47 ; ecx 910
T vroundss_imm1, vin_80, vin_80 ; ecx 911
T vroundss_imm1, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 912
T vroundss_imm1, f32_4F000000, f32_4F000000 ; ecx 913
T vroundss_imm1, f32_5F000000, f32_5F000000 ; ecx 914
T vroundss_imm1, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 915
T vroundss_imm1, f32_7F800000, f32_7F800000 ; ecx 916
T vroundss_imm1, f32_FF800000, f32_FF800000 ; ecx 917
T vroundss_imm2, vin_74, vexp_43 ; ecx 918
T vroundss_imm2, vin_75, vexp_52 ; ecx 919
T vroundss_imm2, vin_76, vexp_43 ; ecx 920
T vroundss_imm2, vin_77, vexp_53 ; ecx 921
T vroundss_imm2, f32_C0200000, vexp_46 ; ecx 922
T vroundss_imm2, vin_78, vexp_47 ; ecx 923
T vroundss_imm2, vin_79, vexp_54 ; ecx 924
T vroundss_imm2, vexp_47, vexp_47 ; ecx 925
T vroundss_imm2, vin_80, vin_80 ; ecx 926
T vroundss_imm2, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 927
T vroundss_imm2, f32_4F000000, f32_4F000000 ; ecx 928
T vroundss_imm2, f32_5F000000, f32_5F000000 ; ecx 929
T vroundss_imm2, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 930
T vroundss_imm2, f32_7F800000, f32_7F800000 ; ecx 931
T vroundss_imm2, f32_FF800000, f32_FF800000 ; ecx 932
T vroundss_imm3, vin_74, vexp_43 ; ecx 933
T vroundss_imm3, vin_75, vexp_44 ; ecx 934
T vroundss_imm3, vin_76, vexp_43 ; ecx 935
T vroundss_imm3, vin_77, vexp_45 ; ecx 936
T vroundss_imm3, f32_C0200000, vexp_46 ; ecx 937
T vroundss_imm3, vin_78, vexp_51 ; ecx 938
T vroundss_imm3, vin_79, vexp_54 ; ecx 939
T vroundss_imm3, vexp_47, vexp_47 ; ecx 940
T vroundss_imm3, vin_80, vin_80 ; ecx 941
T vroundss_imm3, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 942
T vroundss_imm3, f32_4F000000, f32_4F000000 ; ecx 943
T vroundss_imm3, f32_5F000000, f32_5F000000 ; ecx 944
T vroundss_imm3, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 945
T vroundss_imm3, f32_7F800000, f32_7F800000 ; ecx 946
T vroundss_imm3, f32_FF800000, f32_FF800000 ; ecx 947
T vroundss_imm4, vin_74, vexp_43 ; ecx 948
T vroundss_imm4, vin_75, vexp_44 ; ecx 949
T vroundss_imm4, vin_76, vexp_43 ; ecx 950
T vroundss_imm4, vin_77, vexp_45 ; ecx 951
T vroundss_imm4, f32_C0200000, vexp_46 ; ecx 952
T vroundss_imm4, vin_78, vexp_47 ; ecx 953
T vroundss_imm4, vin_79, vexp_48 ; ecx 954
T vroundss_imm4, vexp_47, vexp_47 ; ecx 955
T vroundss_imm4, vin_80, vin_80 ; ecx 956
T vroundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 957
T vroundss_imm4, f32_4F000000, f32_4F000000 ; ecx 958
T vroundss_imm4, f32_5F000000, f32_5F000000 ; ecx 959
T vroundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 960
T vroundss_imm4, f32_7F800000, f32_7F800000 ; ecx 961
T vroundss_imm4, f32_FF800000, f32_FF800000 ; ecx 962
T vroundsd_imm0, vin_81, vexp_55 ; ecx 963
T vroundsd_imm0, vin_82, vexp_56 ; ecx 964
T vroundsd_imm0, vin_83, vexp_55 ; ecx 965
T vroundsd_imm0, vin_84, vexp_57 ; ecx 966
T vroundsd_imm0, f64_C004000000000000, vexp_58 ; ecx 967
T vroundsd_imm0, vin_85, vexp_59 ; ecx 968
T vroundsd_imm0, vin_86, vexp_60 ; ecx 969
T vroundsd_imm0, vexp_59, vexp_59 ; ecx 970
T vroundsd_imm0, vin_87, vin_87 ; ecx 971
T vroundsd_imm0, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 972
T vroundsd_imm0, f64_41E0000000000000, f64_41E0000000000000 ; ecx 973
T vroundsd_imm0, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 974
T vroundsd_imm0, f64_43E0000000000000, f64_43E0000000000000 ; ecx 975
T vroundsd_imm0, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 976
T vroundsd_imm0, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 977
T vroundsd_imm0, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 978
T vroundsd_imm1, vin_81, vexp_61 ; ecx 979
T vroundsd_imm1, vin_82, vexp_56 ; ecx 980
T vroundsd_imm1, vin_83, vexp_61 ; ecx 981
T vroundsd_imm1, vin_84, vexp_57 ; ecx 982
T vroundsd_imm1, f64_C004000000000000, vexp_62 ; ecx 983
T vroundsd_imm1, vin_85, vexp_63 ; ecx 984
T vroundsd_imm1, vin_86, vexp_60 ; ecx 985
T vroundsd_imm1, vexp_59, vexp_59 ; ecx 986
T vroundsd_imm1, vin_87, vin_87 ; ecx 987
T vroundsd_imm1, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 988
T vroundsd_imm1, f64_41E0000000000000, f64_41E0000000000000 ; ecx 989
T vroundsd_imm1, f64_C1E0000000100000, f64_C1E0000000200000 ; ecx 990
T vroundsd_imm1, f64_43E0000000000000, f64_43E0000000000000 ; ecx 991
T vroundsd_imm1, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 992
T vroundsd_imm1, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 993
T vroundsd_imm1, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 994
T vroundsd_imm2, vin_81, vexp_55 ; ecx 995
T vroundsd_imm2, vin_82, vexp_64 ; ecx 996
T vroundsd_imm2, vin_83, vexp_55 ; ecx 997
T vroundsd_imm2, vin_84, vexp_65 ; ecx 998
T vroundsd_imm2, f64_C004000000000000, vexp_58 ; ecx 999
T vroundsd_imm2, vin_85, vexp_59 ; ecx 1000
T vroundsd_imm2, vin_86, vexp_66 ; ecx 1001
T vroundsd_imm2, vexp_59, vexp_59 ; ecx 1002
T vroundsd_imm2, vin_87, vin_87 ; ecx 1003
T vroundsd_imm2, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 1004
T vroundsd_imm2, f64_41E0000000000000, f64_41E0000000000000 ; ecx 1005
T vroundsd_imm2, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 1006
T vroundsd_imm2, f64_43E0000000000000, f64_43E0000000000000 ; ecx 1007
T vroundsd_imm2, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 1008
T vroundsd_imm2, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 1009
T vroundsd_imm2, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 1010
T vroundsd_imm3, vin_81, vexp_55 ; ecx 1011
T vroundsd_imm3, vin_82, vexp_56 ; ecx 1012
T vroundsd_imm3, vin_83, vexp_55 ; ecx 1013
T vroundsd_imm3, vin_84, vexp_57 ; ecx 1014
T vroundsd_imm3, f64_C004000000000000, vexp_58 ; ecx 1015
T vroundsd_imm3, vin_85, vexp_63 ; ecx 1016
T vroundsd_imm3, vin_86, vexp_66 ; ecx 1017
T vroundsd_imm3, vexp_59, vexp_59 ; ecx 1018
T vroundsd_imm3, vin_87, vin_87 ; ecx 1019
T vroundsd_imm3, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 1020
T vroundsd_imm3, f64_41E0000000000000, f64_41E0000000000000 ; ecx 1021
T vroundsd_imm3, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 1022
T vroundsd_imm3, f64_43E0000000000000, f64_43E0000000000000 ; ecx 1023
T vroundsd_imm3, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 1024
T vroundsd_imm3, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 1025
T vroundsd_imm3, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 1026
T vroundsd_imm4, vin_81, vexp_55 ; ecx 1027
T vroundsd_imm4, vin_82, vexp_56 ; ecx 1028
T vroundsd_imm4, vin_83, vexp_55 ; ecx 1029
T vroundsd_imm4, vin_84, vexp_57 ; ecx 1030
T vroundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 1031
T vroundsd_imm4, vin_85, vexp_59 ; ecx 1032
T vroundsd_imm4, vin_86, vexp_60 ; ecx 1033
T vroundsd_imm4, vexp_59, vexp_59 ; ecx 1034
T vroundsd_imm4, vin_87, vin_87 ; ecx 1035
T vroundsd_imm4, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 1036
T vroundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 1037
T vroundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 1038
T vroundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 1039
T vroundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 1040
T vroundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 1041
T vroundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 1042
T vroundps_xmm_imm0, vin_88, vexp_67 ; ecx 1043
T vroundps_xmm_imm0, vin_89, vexp_68 ; ecx 1044
T vroundps_xmm_imm0, vin_90, vin_90 ; ecx 1045
T vroundps_xmm_imm0, vin_91, vin_91 ; ecx 1046
T vroundps_xmm_imm0, vin_92, vexp_69 ; ecx 1047
T vroundps_xmm_imm0, vin_93, vexp_70 ; ecx 1048
T vroundps_xmm_imm0, vin_94, vin_94 ; ecx 1049
T vroundps_xmm_imm0, vin_95, vin_95 ; ecx 1050
T vroundps_xmm_imm1, vin_88, vexp_71 ; ecx 1051
T vroundps_xmm_imm1, vin_89, vexp_72 ; ecx 1052
T vroundps_xmm_imm1, vin_90, vin_90 ; ecx 1053
T vroundps_xmm_imm1, vin_91, vin_91 ; ecx 1054
T vroundps_xmm_imm1, vin_92, vexp_73 ; ecx 1055
T vroundps_xmm_imm1, vin_93, vexp_74 ; ecx 1056
T vroundps_xmm_imm1, vin_94, vin_94 ; ecx 1057
T vroundps_xmm_imm1, vin_95, vin_95 ; ecx 1058
T vroundps_xmm_imm2, vin_88, vexp_75 ; ecx 1059
T vroundps_xmm_imm2, vin_89, vexp_76 ; ecx 1060
T vroundps_xmm_imm2, vin_90, vin_90 ; ecx 1061
T vroundps_xmm_imm2, vin_91, vin_91 ; ecx 1062
T vroundps_xmm_imm2, vin_92, vexp_77 ; ecx 1063
T vroundps_xmm_imm2, vin_93, vexp_78 ; ecx 1064
T vroundps_xmm_imm2, vin_94, vin_94 ; ecx 1065
T vroundps_xmm_imm2, vin_95, vin_95 ; ecx 1066
T vroundps_xmm_imm3, vin_88, vexp_67 ; ecx 1067
T vroundps_xmm_imm3, vin_89, vexp_79 ; ecx 1068
T vroundps_xmm_imm3, vin_90, vin_90 ; ecx 1069
T vroundps_xmm_imm3, vin_91, vin_91 ; ecx 1070
T vroundps_xmm_imm3, vin_92, vexp_69 ; ecx 1071
T vroundps_xmm_imm3, vin_93, vexp_80 ; ecx 1072
T vroundps_xmm_imm3, vin_94, vin_94 ; ecx 1073
T vroundps_xmm_imm3, vin_95, vin_95 ; ecx 1074
T vroundps_xmm_imm4, vin_88, vexp_67 ; ecx 1075
T vroundps_xmm_imm4, vin_89, vexp_68 ; ecx 1076
T vroundps_xmm_imm4, vin_90, vin_90 ; ecx 1077
T vroundps_xmm_imm4, vin_91, vin_91 ; ecx 1078
T vroundps_xmm_imm4, vin_92, vexp_69 ; ecx 1079
T vroundps_xmm_imm4, vin_93, vexp_70 ; ecx 1080
T vroundps_xmm_imm4, vin_94, vin_94 ; ecx 1081
T vroundps_xmm_imm4, vin_95, vin_95 ; ecx 1082
T vroundps_ymm_imm0, vin_112, vexp_108 ; ecx 1083
T vroundps_ymm_imm0, vin_113, vin_113 ; ecx 1084
T vroundps_ymm_imm0, vin_114, vexp_109 ; ecx 1085
T vroundps_ymm_imm0, vin_115, vin_115 ; ecx 1086
T vroundps_ymm_imm1, vin_112, vexp_110 ; ecx 1087
T vroundps_ymm_imm1, vin_113, vin_113 ; ecx 1088
T vroundps_ymm_imm1, vin_114, vexp_111 ; ecx 1089
T vroundps_ymm_imm1, vin_115, vin_115 ; ecx 1090
T vroundps_ymm_imm2, vin_112, vexp_112 ; ecx 1091
T vroundps_ymm_imm2, vin_113, vin_113 ; ecx 1092
T vroundps_ymm_imm2, vin_114, vexp_113 ; ecx 1093
T vroundps_ymm_imm2, vin_115, vin_115 ; ecx 1094
T vroundps_ymm_imm3, vin_112, vexp_114 ; ecx 1095
T vroundps_ymm_imm3, vin_113, vin_113 ; ecx 1096
T vroundps_ymm_imm3, vin_114, vexp_115 ; ecx 1097
T vroundps_ymm_imm3, vin_115, vin_115 ; ecx 1098
T vroundps_ymm_imm4, vin_112, vexp_108 ; ecx 1099
T vroundps_ymm_imm4, vin_113, vin_113 ; ecx 1100
T vroundps_ymm_imm4, vin_114, vexp_109 ; ecx 1101
T vroundps_ymm_imm4, vin_115, vin_115 ; ecx 1102
T vroundpd_xmm_imm0, vin_96, vexp_55 ; ecx 1103
T vroundpd_xmm_imm0, vin_97, vexp_81 ; ecx 1104
T vroundpd_xmm_imm0, vin_98, vexp_82 ; ecx 1105
T vroundpd_xmm_imm0, vin_99, vexp_83 ; ecx 1106
T vroundpd_xmm_imm0, vin_100, vexp_84 ; ecx 1107
T vroundpd_xmm_imm0, vin_101, vin_27 ; ecx 1108
T vroundpd_xmm_imm0, vin_102, vin_102 ; ecx 1109
T vroundpd_xmm_imm0, vin_20, vin_20 ; ecx 1110
T vroundpd_xmm_imm0, vin_103, vexp_85 ; ecx 1111
T vroundpd_xmm_imm0, vin_104, vexp_86 ; ecx 1112
T vroundpd_xmm_imm0, vin_105, vexp_87 ; ecx 1113
T vroundpd_xmm_imm0, vin_106, vexp_88 ; ecx 1114
T vroundpd_xmm_imm0, vin_107, vin_107 ; ecx 1115
T vroundpd_xmm_imm0, vin_108, vexp_89 ; ecx 1116
T vroundpd_xmm_imm0, vin_109, vexp_90 ; ecx 1117
T vroundpd_xmm_imm0, vin_110, vin_110 ; ecx 1118
T vroundpd_xmm_imm0, vin_111, vin_111 ; ecx 1119
T vroundpd_xmm_imm1, vin_96, vexp_61 ; ecx 1120
T vroundpd_xmm_imm1, vin_97, vexp_91 ; ecx 1121
T vroundpd_xmm_imm1, vin_98, vexp_92 ; ecx 1122
T vroundpd_xmm_imm1, vin_99, vexp_83 ; ecx 1123
T vroundpd_xmm_imm1, vin_100, vexp_93 ; ecx 1124
T vroundpd_xmm_imm1, vin_101, vexp_94 ; ecx 1125
T vroundpd_xmm_imm1, vin_102, vin_102 ; ecx 1126
T vroundpd_xmm_imm1, vin_20, vin_20 ; ecx 1127
T vroundpd_xmm_imm1, vin_103, vexp_95 ; ecx 1128
T vroundpd_xmm_imm1, vin_104, vexp_96 ; ecx 1129
T vroundpd_xmm_imm1, vin_105, vexp_97 ; ecx 1130
T vroundpd_xmm_imm1, vin_106, vexp_98 ; ecx 1131
T vroundpd_xmm_imm1, vin_107, vin_107 ; ecx 1132
T vroundpd_xmm_imm1, vin_108, vexp_99 ; ecx 1133
T vroundpd_xmm_imm1, vin_109, vexp_100 ; ecx 1134
T vroundpd_xmm_imm1, vin_110, vin_110 ; ecx 1135
T vroundpd_xmm_imm1, vin_111, vin_111 ; ecx 1136
T vroundpd_xmm_imm2, vin_96, vexp_101 ; ecx 1137
T vroundpd_xmm_imm2, vin_97, vexp_102 ; ecx 1138
T vroundpd_xmm_imm2, vin_98, vexp_82 ; ecx 1139
T vroundpd_xmm_imm2, vin_99, vexp_103 ; ecx 1140
T vroundpd_xmm_imm2, vin_100, vexp_84 ; ecx 1141
T vroundpd_xmm_imm2, vin_101, vin_27 ; ecx 1142
T vroundpd_xmm_imm2, vin_102, vin_102 ; ecx 1143
T vroundpd_xmm_imm2, vin_20, vin_20 ; ecx 1144
T vroundpd_xmm_imm2, vin_103, vexp_85 ; ecx 1145
T vroundpd_xmm_imm2, vin_104, vexp_85 ; ecx 1146
T vroundpd_xmm_imm2, vin_105, vexp_104 ; ecx 1147
T vroundpd_xmm_imm2, vin_106, vexp_105 ; ecx 1148
T vroundpd_xmm_imm2, vin_107, vin_107 ; ecx 1149
T vroundpd_xmm_imm2, vin_108, vexp_89 ; ecx 1150
T vroundpd_xmm_imm2, vin_109, vexp_90 ; ecx 1151
T vroundpd_xmm_imm2, vin_110, vin_110 ; ecx 1152
T vroundpd_xmm_imm2, vin_111, vin_111 ; ecx 1153
T vroundpd_xmm_imm3, vin_96, vexp_55 ; ecx 1154
T vroundpd_xmm_imm3, vin_97, vexp_81 ; ecx 1155
T vroundpd_xmm_imm3, vin_98, vexp_106 ; ecx 1156
T vroundpd_xmm_imm3, vin_99, vexp_103 ; ecx 1157
T vroundpd_xmm_imm3, vin_100, vexp_93 ; ecx 1158
T vroundpd_xmm_imm3, vin_101, vin_27 ; ecx 1159
T vroundpd_xmm_imm3, vin_102, vin_102 ; ecx 1160
T vroundpd_xmm_imm3, vin_20, vin_20 ; ecx 1161
T vroundpd_xmm_imm3, vin_103, vexp_85 ; ecx 1162
T vroundpd_xmm_imm3, vin_104, vexp_86 ; ecx 1163
T vroundpd_xmm_imm3, vin_105, vexp_87 ; ecx 1164
T vroundpd_xmm_imm3, vin_106, vexp_107 ; ecx 1165
T vroundpd_xmm_imm3, vin_107, vin_107 ; ecx 1166
T vroundpd_xmm_imm3, vin_108, vexp_99 ; ecx 1167
T vroundpd_xmm_imm3, vin_109, vexp_90 ; ecx 1168
T vroundpd_xmm_imm3, vin_110, vin_110 ; ecx 1169
T vroundpd_xmm_imm3, vin_111, vin_111 ; ecx 1170
T vroundpd_xmm_imm4, vin_96, vexp_55 ; ecx 1171
T vroundpd_xmm_imm4, vin_97, vexp_81 ; ecx 1172
T vroundpd_xmm_imm4, vin_98, vexp_82 ; ecx 1173
T vroundpd_xmm_imm4, vin_99, vexp_83 ; ecx 1174
T vroundpd_xmm_imm4, vin_100, vexp_84 ; ecx 1175
T vroundpd_xmm_imm4, vin_101, vin_27 ; ecx 1176
T vroundpd_xmm_imm4, vin_102, vin_102 ; ecx 1177
T vroundpd_xmm_imm4, vin_20, vin_20 ; ecx 1178
T vroundpd_xmm_imm4, vin_103, vexp_85 ; ecx 1179
T vroundpd_xmm_imm4, vin_104, vexp_86 ; ecx 1180
T vroundpd_xmm_imm4, vin_105, vexp_87 ; ecx 1181
T vroundpd_xmm_imm4, vin_106, vexp_88 ; ecx 1182
T vroundpd_xmm_imm4, vin_107, vin_107 ; ecx 1183
T vroundpd_xmm_imm4, vin_108, vexp_89 ; ecx 1184
T vroundpd_xmm_imm4, vin_109, vexp_90 ; ecx 1185
T vroundpd_xmm_imm4, vin_110, vin_110 ; ecx 1186
T vroundpd_xmm_imm4, vin_111, vin_111 ; ecx 1187
T vroundpd_ymm_imm0, vin_116, vexp_116 ; ecx 1188
T vroundpd_ymm_imm0, vin_117, vexp_117 ; ecx 1189
T vroundpd_ymm_imm0, vin_118, vexp_118 ; ecx 1190
T vroundpd_ymm_imm0, vin_119, vin_119 ; ecx 1191
T vroundpd_ymm_imm0, vin_120, vexp_119 ; ecx 1192
T vroundpd_ymm_imm0, vin_121, vexp_120 ; ecx 1193
T vroundpd_ymm_imm0, vin_122, vexp_121 ; ecx 1194
T vroundpd_ymm_imm0, vin_123, vexp_122 ; ecx 1195
T vroundpd_ymm_imm0, vin_124, vin_124 ; ecx 1196
T vroundpd_ymm_imm1, vin_116, vexp_123 ; ecx 1197
T vroundpd_ymm_imm1, vin_117, vexp_124 ; ecx 1198
T vroundpd_ymm_imm1, vin_118, vexp_125 ; ecx 1199
T vroundpd_ymm_imm1, vin_119, vin_119 ; ecx 1200
T vroundpd_ymm_imm1, vin_120, vexp_126 ; ecx 1201
T vroundpd_ymm_imm1, vin_121, vexp_127 ; ecx 1202
T vroundpd_ymm_imm1, vin_122, vexp_128 ; ecx 1203
T vroundpd_ymm_imm1, vin_123, vexp_129 ; ecx 1204
T vroundpd_ymm_imm1, vin_124, vin_124 ; ecx 1205
T vroundpd_ymm_imm2, vin_116, vexp_130 ; ecx 1206
T vroundpd_ymm_imm2, vin_117, vexp_131 ; ecx 1207
T vroundpd_ymm_imm2, vin_118, vexp_118 ; ecx 1208
T vroundpd_ymm_imm2, vin_119, vin_119 ; ecx 1209
T vroundpd_ymm_imm2, vin_120, vexp_132 ; ecx 1210
T vroundpd_ymm_imm2, vin_121, vexp_133 ; ecx 1211
T vroundpd_ymm_imm2, vin_122, vexp_121 ; ecx 1212
T vroundpd_ymm_imm2, vin_123, vexp_122 ; ecx 1213
T vroundpd_ymm_imm2, vin_124, vin_124 ; ecx 1214
T vroundpd_ymm_imm3, vin_116, vexp_116 ; ecx 1215
T vroundpd_ymm_imm3, vin_117, vexp_134 ; ecx 1216
T vroundpd_ymm_imm3, vin_118, vexp_135 ; ecx 1217
T vroundpd_ymm_imm3, vin_119, vin_119 ; ecx 1218
T vroundpd_ymm_imm3, vin_120, vexp_119 ; ecx 1219
T vroundpd_ymm_imm3, vin_121, vexp_136 ; ecx 1220
T vroundpd_ymm_imm3, vin_122, vexp_128 ; ecx 1221
T vroundpd_ymm_imm3, vin_123, vexp_122 ; ecx 1222
T vroundpd_ymm_imm3, vin_124, vin_124 ; ecx 1223
T vroundpd_ymm_imm4, vin_116, vexp_116 ; ecx 1224
T vroundpd_ymm_imm4, vin_117, vexp_117 ; ecx 1225
T vroundpd_ymm_imm4, vin_118, vexp_118 ; ecx 1226
T vroundpd_ymm_imm4, vin_119, vin_119 ; ecx 1227
T vroundpd_ymm_imm4, vin_120, vexp_119 ; ecx 1228
T vroundpd_ymm_imm4, vin_121, vexp_120 ; ecx 1229
T vroundpd_ymm_imm4, vin_122, vexp_121 ; ecx 1230
T vroundpd_ymm_imm4, vin_123, vexp_122 ; ecx 1231
T vroundpd_ymm_imm4, vin_124, vin_124 ; ecx 1232
ldmxcsr [rel mxcsr_rd]
T cvtss2si_r32, f32_3FC00000, r32_00000001 ; ecx 1233
T cvtss2si_r32, f32_C0200000, r32_FFFFFFFD ; ecx 1234
T cvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1235
T cvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 1236
T cvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 1237
T cvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 1238
T cvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 1239
T cvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 1240
T cvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 1241
T cvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 1242
T cvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 1243
T cvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 1244
T cvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 1245
T cvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 1246
T cvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 1247
T cvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 1248
T cvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 1249
T cvtss2si_r64, f32_3FC00000, r32_00000001 ; ecx 1250
T cvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFD ; ecx 1251
T cvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1252
T cvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 1253
T cvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 1254
T cvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 1255
T cvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 1256
T cvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 1257
T cvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 1258
T cvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 1259
T cvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 1260
T cvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 1261
T cvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 1262
T cvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 1263
T cvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 1264
T cvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 1265
T cvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 1266
T cvtsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 1267
T cvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFD ; ecx 1268
T cvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1269
T cvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1270
T cvtsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1271
T cvtsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1272
T cvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1273
T cvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 1274
T cvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 1275
T cvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 1276
T cvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 1277
T cvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 1278
T cvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 1279
T cvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 1280
T cvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 1281
T cvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 1282
T cvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 1283
T cvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 1284
T cvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 1285
T cvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 1286
T cvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 1287
T cvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 1288
T cvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 1289
T cvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 1290
T cvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 1291
T cvtsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 1292
T cvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFD ; ecx 1293
T cvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1294
T cvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1295
T cvtsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1296
T cvtsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1297
T cvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1298
T cvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 1299
T cvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 1300
T cvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF7FFFFFFF ; ecx 1301
T cvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF7FFFFFFF ; ecx 1302
T cvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF7FFFFFFF ; ecx 1303
T cvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF7FFFFFFF ; ecx 1304
T cvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 1305
T cvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 1306
T cvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 1307
T cvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 1308
T cvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 1309
T cvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1310
T cvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1311
T cvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 1312
T cvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 1313
T cvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 1314
T cvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 1315
T cvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 1316
T cvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 1317
T cvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 1318
T cvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1319
T cvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 1320
T cvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 1321
T cvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 1322
T cvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 1323
T cvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 1324
T cvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 1325
T cvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 1326
T cvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 1327
T cvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 1328
T cvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 1329
T cvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 1330
T cvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 1331
T cvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 1332
T cvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 1333
T cvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 1334
T cvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 1335
T cvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1336
T cvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 1337
T cvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 1338
T cvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 1339
T cvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 1340
T cvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 1341
T cvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 1342
T cvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 1343
T cvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 1344
T cvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 1345
T cvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 1346
T cvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 1347
T cvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 1348
T cvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 1349
T cvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 1350
T cvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 1351
T cvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 1352
T cvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1353
T cvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1354
T cvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1355
T cvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1356
T cvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1357
T cvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 1358
T cvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 1359
T cvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 1360
T cvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 1361
T cvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 1362
T cvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 1363
T cvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 1364
T cvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 1365
T cvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 1366
T cvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 1367
T cvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 1368
T cvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 1369
T cvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 1370
T cvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 1371
T cvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 1372
T cvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 1373
T cvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 1374
T cvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 1375
T cvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 1376
T cvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 1377
T cvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1378
T cvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1379
T cvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1380
T cvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1381
T cvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1382
T cvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 1383
T cvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 1384
T cvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 1385
T cvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 1386
T cvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 1387
T cvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 1388
T cvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 1389
T cvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 1390
T cvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 1391
T cvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 1392
T cvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 1393
T cvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1394
T cvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1395
T cvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 1396
T cvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 1397
T cvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 1398
T cvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 1399
T cvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 1400
T vcvtss2si_r32, f32_3FC00000, r32_00000001 ; ecx 1401
T vcvtss2si_r32, f32_C0200000, r32_FFFFFFFD ; ecx 1402
T vcvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1403
T vcvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 1404
T vcvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 1405
T vcvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 1406
T vcvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 1407
T vcvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 1408
T vcvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 1409
T vcvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 1410
T vcvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 1411
T vcvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 1412
T vcvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 1413
T vcvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 1414
T vcvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 1415
T vcvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 1416
T vcvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 1417
T vcvtss2si_r64, f32_3FC00000, r32_00000001 ; ecx 1418
T vcvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFD ; ecx 1419
T vcvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1420
T vcvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 1421
T vcvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 1422
T vcvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 1423
T vcvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 1424
T vcvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 1425
T vcvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 1426
T vcvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 1427
T vcvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 1428
T vcvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 1429
T vcvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 1430
T vcvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 1431
T vcvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 1432
T vcvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 1433
T vcvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 1434
T vcvtsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 1435
T vcvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFD ; ecx 1436
T vcvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1437
T vcvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1438
T vcvtsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1439
T vcvtsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1440
T vcvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1441
T vcvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 1442
T vcvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 1443
T vcvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 1444
T vcvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 1445
T vcvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 1446
T vcvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 1447
T vcvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 1448
T vcvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 1449
T vcvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 1450
T vcvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 1451
T vcvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 1452
T vcvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 1453
T vcvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 1454
T vcvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 1455
T vcvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 1456
T vcvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 1457
T vcvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 1458
T vcvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 1459
T vcvtsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 1460
T vcvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFD ; ecx 1461
T vcvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1462
T vcvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1463
T vcvtsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1464
T vcvtsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1465
T vcvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1466
T vcvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 1467
T vcvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 1468
T vcvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF7FFFFFFF ; ecx 1469
T vcvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF7FFFFFFF ; ecx 1470
T vcvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF7FFFFFFF ; ecx 1471
T vcvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF7FFFFFFF ; ecx 1472
T vcvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 1473
T vcvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 1474
T vcvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 1475
T vcvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 1476
T vcvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 1477
T vcvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1478
T vcvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1479
T vcvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 1480
T vcvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 1481
T vcvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 1482
T vcvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 1483
T vcvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 1484
T vcvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 1485
T vcvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 1486
T vcvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1487
T vcvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 1488
T vcvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 1489
T vcvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 1490
T vcvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 1491
T vcvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 1492
T vcvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 1493
T vcvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 1494
T vcvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 1495
T vcvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 1496
T vcvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 1497
T vcvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 1498
T vcvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 1499
T vcvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 1500
T vcvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 1501
T vcvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 1502
T vcvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 1503
T vcvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1504
T vcvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 1505
T vcvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 1506
T vcvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 1507
T vcvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 1508
T vcvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 1509
T vcvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 1510
T vcvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 1511
T vcvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 1512
T vcvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 1513
T vcvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 1514
T vcvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 1515
T vcvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 1516
T vcvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 1517
T vcvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 1518
T vcvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 1519
T vcvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 1520
T vcvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1521
T vcvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1522
T vcvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1523
T vcvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1524
T vcvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1525
T vcvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 1526
T vcvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 1527
T vcvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 1528
T vcvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 1529
T vcvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 1530
T vcvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 1531
T vcvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 1532
T vcvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 1533
T vcvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 1534
T vcvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 1535
T vcvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 1536
T vcvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 1537
T vcvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 1538
T vcvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 1539
T vcvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 1540
T vcvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 1541
T vcvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 1542
T vcvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 1543
T vcvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 1544
T vcvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 1545
T vcvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 1546
T vcvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 1547
T vcvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 1548
T vcvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 1549
T vcvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 1550
T vcvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 1551
T vcvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 1552
T vcvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 1553
T vcvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 1554
T vcvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 1555
T vcvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 1556
T vcvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 1557
T vcvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 1558
T vcvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 1559
T vcvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 1560
T vcvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 1561
T vcvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1562
T vcvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 1563
T vcvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 1564
T vcvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 1565
T vcvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 1566
T vcvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 1567
T vcvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 1568
T cvtps2dq, vin_0, vexp_137 ; ecx 1569
T cvtps2dq, vin_1, vexp_1 ; ecx 1570
T cvtps2dq, vin_2, vexp_1 ; ecx 1571
T cvtps2dq, vin_3, vexp_1 ; ecx 1572
T cvtps2dq, vin_4, vexp_2 ; ecx 1573
T cvtps2dq, vin_5, vexp_138 ; ecx 1574
T cvtps2dq, vin_6, vexp_1 ; ecx 1575
T cvtps2dq, vin_7, vexp_1 ; ecx 1576
T cvtps2dq, vin_8, vexp_1 ; ecx 1577
T cvtps2dq, vin_9, vexp_4 ; ecx 1578
T cvttps2dq, vin_0, vexp_5 ; ecx 1579
T cvttps2dq, vin_1, vexp_1 ; ecx 1580
T cvttps2dq, vin_2, vexp_1 ; ecx 1581
T cvttps2dq, vin_3, vexp_1 ; ecx 1582
T cvttps2dq, vin_4, vexp_2 ; ecx 1583
T cvttps2dq, vin_5, vexp_6 ; ecx 1584
T cvttps2dq, vin_6, vexp_1 ; ecx 1585
T cvttps2dq, vin_7, vexp_1 ; ecx 1586
T cvttps2dq, vin_8, vexp_1 ; ecx 1587
T cvttps2dq, vin_9, vexp_4 ; ecx 1588
T cvtpd2dq, vin_10, vexp_139 ; ecx 1589
T cvtpd2dq, vin_11, vexp_8 ; ecx 1590
T cvtpd2dq, vin_12, vexp_8 ; ecx 1591
T cvtpd2dq, vin_13, vexp_13 ; ecx 1592
T cvtpd2dq, vin_14, vexp_9 ; ecx 1593
T cvtpd2dq, vin_15, vexp_9 ; ecx 1594
T cvtpd2dq, vin_16, vexp_9 ; ecx 1595
T cvtpd2dq, vin_17, vexp_9 ; ecx 1596
T cvtpd2dq, vin_18, vexp_9 ; ecx 1597
T cvtpd2dq, vin_19, vexp_9 ; ecx 1598
T cvtpd2dq, vin_20, vexp_9 ; ecx 1599
T cvtpd2dq, vin_21, vexp_9 ; ecx 1600
T cvtpd2dq, vin_22, vexp_10 ; ecx 1601
T cvtpd2dq, vin_23, vexp_15 ; ecx 1602
T cvtpd2dq, vin_24, vexp_140 ; ecx 1603
T cvtpd2dq, vin_25, vexp_8 ; ecx 1604
T cvtpd2dq, vin_26, vexp_8 ; ecx 1605
T cvtpd2dq, vin_27, vexp_9 ; ecx 1606
T cvtpd2dq, vin_28, vexp_9 ; ecx 1607
T cvtpd2dq, vin_29, vexp_9 ; ecx 1608
T cvtpd2dq, vin_30, vexp_9 ; ecx 1609
T cvtpd2dq, vin_31, vexp_9 ; ecx 1610
T cvtpd2dq, vin_32, vexp_9 ; ecx 1611
T cvtpd2dq, vin_33, vexp_9 ; ecx 1612
T cvtpd2dq, vin_34, vexp_9 ; ecx 1613
T cvtpd2dq, vin_35, vexp_9 ; ecx 1614
T cvttpd2dq, vin_10, vexp_14 ; ecx 1615
T cvttpd2dq, vin_11, vexp_8 ; ecx 1616
T cvttpd2dq, vin_12, vexp_8 ; ecx 1617
T cvttpd2dq, vin_13, vexp_13 ; ecx 1618
T cvttpd2dq, vin_14, vexp_9 ; ecx 1619
T cvttpd2dq, vin_15, vexp_9 ; ecx 1620
T cvttpd2dq, vin_16, vexp_9 ; ecx 1621
T cvttpd2dq, vin_17, vexp_9 ; ecx 1622
T cvttpd2dq, vin_18, vexp_9 ; ecx 1623
T cvttpd2dq, vin_19, vexp_9 ; ecx 1624
T cvttpd2dq, vin_20, vexp_9 ; ecx 1625
T cvttpd2dq, vin_21, vexp_9 ; ecx 1626
T cvttpd2dq, vin_22, vexp_10 ; ecx 1627
T cvttpd2dq, vin_23, vexp_15 ; ecx 1628
T cvttpd2dq, vin_24, vexp_12 ; ecx 1629
T cvttpd2dq, vin_25, vexp_8 ; ecx 1630
T cvttpd2dq, vin_26, vexp_8 ; ecx 1631
T cvttpd2dq, vin_27, vexp_9 ; ecx 1632
T cvttpd2dq, vin_28, vexp_9 ; ecx 1633
T cvttpd2dq, vin_29, vexp_9 ; ecx 1634
T cvttpd2dq, vin_30, vexp_9 ; ecx 1635
T cvttpd2dq, vin_31, vexp_9 ; ecx 1636
T cvttpd2dq, vin_32, vexp_9 ; ecx 1637
T cvttpd2dq, vin_33, vexp_9 ; ecx 1638
T cvttpd2dq, vin_34, vexp_9 ; ecx 1639
T cvttpd2dq, vin_35, vexp_9 ; ecx 1640
T cvtps2pi, vin_36, vexp_141 ; ecx 1641
T cvtps2pi, vin_37, vexp_17 ; ecx 1642
T cvtps2pi, vin_38, vexp_18 ; ecx 1643
T cvtps2pi, vin_39, vexp_18 ; ecx 1644
T cvtps2pi, vin_40, vexp_18 ; ecx 1645
T cvtps2pi, vin_41, vexp_18 ; ecx 1646
T cvtps2pi, vin_42, vexp_18 ; ecx 1647
T cvtps2pi, vin_43, vexp_18 ; ecx 1648
T cvtps2pi, vin_44, vexp_19 ; ecx 1649
T cvtps2pi, vin_45, vexp_23 ; ecx 1650
T cvtps2pi, vin_46, vexp_142 ; ecx 1651
T cvtps2pi, vin_47, vexp_18 ; ecx 1652
T cvtps2pi, vin_48, vexp_18 ; ecx 1653
T cvtps2pi, vin_49, vexp_18 ; ecx 1654
T cvtps2pi, vin_50, vexp_18 ; ecx 1655
T cvtps2pi, vin_51, vexp_18 ; ecx 1656
T cvtps2pi, vin_52, vexp_18 ; ecx 1657
T cvtps2pi, vin_53, vexp_18 ; ecx 1658
T cvttps2pi, vin_36, vexp_22 ; ecx 1659
T cvttps2pi, vin_37, vexp_17 ; ecx 1660
T cvttps2pi, vin_38, vexp_18 ; ecx 1661
T cvttps2pi, vin_39, vexp_18 ; ecx 1662
T cvttps2pi, vin_40, vexp_18 ; ecx 1663
T cvttps2pi, vin_41, vexp_18 ; ecx 1664
T cvttps2pi, vin_42, vexp_18 ; ecx 1665
T cvttps2pi, vin_43, vexp_18 ; ecx 1666
T cvttps2pi, vin_44, vexp_19 ; ecx 1667
T cvttps2pi, vin_45, vexp_23 ; ecx 1668
T cvttps2pi, vin_46, vexp_21 ; ecx 1669
T cvttps2pi, vin_47, vexp_18 ; ecx 1670
T cvttps2pi, vin_48, vexp_18 ; ecx 1671
T cvttps2pi, vin_49, vexp_18 ; ecx 1672
T cvttps2pi, vin_50, vexp_18 ; ecx 1673
T cvttps2pi, vin_51, vexp_18 ; ecx 1674
T cvttps2pi, vin_52, vexp_18 ; ecx 1675
T cvttps2pi, vin_53, vexp_18 ; ecx 1676
T cvtpd2pi, vin_10, vexp_141 ; ecx 1677
T cvtpd2pi, vin_11, vexp_24 ; ecx 1678
T cvtpd2pi, vin_12, vexp_24 ; ecx 1679
T cvtpd2pi, vin_13, vexp_26 ; ecx 1680
T cvtpd2pi, vin_14, vexp_18 ; ecx 1681
T cvtpd2pi, vin_15, vexp_18 ; ecx 1682
T cvtpd2pi, vin_16, vexp_18 ; ecx 1683
T cvtpd2pi, vin_17, vexp_18 ; ecx 1684
T cvtpd2pi, vin_18, vexp_18 ; ecx 1685
T cvtpd2pi, vin_19, vexp_18 ; ecx 1686
T cvtpd2pi, vin_20, vexp_18 ; ecx 1687
T cvtpd2pi, vin_21, vexp_18 ; ecx 1688
T cvtpd2pi, vin_22, vexp_19 ; ecx 1689
T cvtpd2pi, vin_23, vexp_23 ; ecx 1690
T cvtpd2pi, vin_24, vexp_143 ; ecx 1691
T cvtpd2pi, vin_25, vexp_24 ; ecx 1692
T cvtpd2pi, vin_26, vexp_24 ; ecx 1693
T cvtpd2pi, vin_27, vexp_18 ; ecx 1694
T cvtpd2pi, vin_28, vexp_18 ; ecx 1695
T cvtpd2pi, vin_29, vexp_18 ; ecx 1696
T cvtpd2pi, vin_30, vexp_18 ; ecx 1697
T cvtpd2pi, vin_31, vexp_18 ; ecx 1698
T cvtpd2pi, vin_32, vexp_18 ; ecx 1699
T cvtpd2pi, vin_33, vexp_18 ; ecx 1700
T cvtpd2pi, vin_34, vexp_18 ; ecx 1701
T cvtpd2pi, vin_35, vexp_18 ; ecx 1702
T cvttpd2pi, vin_10, vexp_22 ; ecx 1703
T cvttpd2pi, vin_11, vexp_24 ; ecx 1704
T cvttpd2pi, vin_12, vexp_24 ; ecx 1705
T cvttpd2pi, vin_13, vexp_26 ; ecx 1706
T cvttpd2pi, vin_14, vexp_18 ; ecx 1707
T cvttpd2pi, vin_15, vexp_18 ; ecx 1708
T cvttpd2pi, vin_16, vexp_18 ; ecx 1709
T cvttpd2pi, vin_17, vexp_18 ; ecx 1710
T cvttpd2pi, vin_18, vexp_18 ; ecx 1711
T cvttpd2pi, vin_19, vexp_18 ; ecx 1712
T cvttpd2pi, vin_20, vexp_18 ; ecx 1713
T cvttpd2pi, vin_21, vexp_18 ; ecx 1714
T cvttpd2pi, vin_22, vexp_19 ; ecx 1715
T cvttpd2pi, vin_23, vexp_23 ; ecx 1716
T cvttpd2pi, vin_24, vexp_25 ; ecx 1717
T cvttpd2pi, vin_25, vexp_24 ; ecx 1718
T cvttpd2pi, vin_26, vexp_24 ; ecx 1719
T cvttpd2pi, vin_27, vexp_18 ; ecx 1720
T cvttpd2pi, vin_28, vexp_18 ; ecx 1721
T cvttpd2pi, vin_29, vexp_18 ; ecx 1722
T cvttpd2pi, vin_30, vexp_18 ; ecx 1723
T cvttpd2pi, vin_31, vexp_18 ; ecx 1724
T cvttpd2pi, vin_32, vexp_18 ; ecx 1725
T cvttpd2pi, vin_33, vexp_18 ; ecx 1726
T cvttpd2pi, vin_34, vexp_18 ; ecx 1727
T cvttpd2pi, vin_35, vexp_18 ; ecx 1728
T vcvtps2dq_xmm, vin_0, vexp_137 ; ecx 1729
T vcvtps2dq_xmm, vin_1, vexp_1 ; ecx 1730
T vcvtps2dq_xmm, vin_2, vexp_1 ; ecx 1731
T vcvtps2dq_xmm, vin_3, vexp_1 ; ecx 1732
T vcvtps2dq_xmm, vin_4, vexp_2 ; ecx 1733
T vcvtps2dq_xmm, vin_5, vexp_138 ; ecx 1734
T vcvtps2dq_xmm, vin_6, vexp_1 ; ecx 1735
T vcvtps2dq_xmm, vin_7, vexp_1 ; ecx 1736
T vcvtps2dq_xmm, vin_8, vexp_1 ; ecx 1737
T vcvtps2dq_xmm, vin_9, vexp_4 ; ecx 1738
T vcvtps2dq_ymm, vin_54, vexp_144 ; ecx 1739
T vcvtps2dq_ymm, vin_55, vexp_28 ; ecx 1740
T vcvtps2dq_ymm, vin_56, vexp_29 ; ecx 1741
T vcvtps2dq_ymm, vin_57, vexp_145 ; ecx 1742
T vcvtps2dq_ymm, vin_58, vexp_28 ; ecx 1743
T vcvtps2dq_ymm, vin_59, vexp_31 ; ecx 1744
T vcvttps2dq_xmm, vin_0, vexp_5 ; ecx 1745
T vcvttps2dq_xmm, vin_1, vexp_1 ; ecx 1746
T vcvttps2dq_xmm, vin_2, vexp_1 ; ecx 1747
T vcvttps2dq_xmm, vin_3, vexp_1 ; ecx 1748
T vcvttps2dq_xmm, vin_4, vexp_2 ; ecx 1749
T vcvttps2dq_xmm, vin_5, vexp_6 ; ecx 1750
T vcvttps2dq_xmm, vin_6, vexp_1 ; ecx 1751
T vcvttps2dq_xmm, vin_7, vexp_1 ; ecx 1752
T vcvttps2dq_xmm, vin_8, vexp_1 ; ecx 1753
T vcvttps2dq_xmm, vin_9, vexp_4 ; ecx 1754
T vcvttps2dq_ymm, vin_54, vexp_32 ; ecx 1755
T vcvttps2dq_ymm, vin_55, vexp_28 ; ecx 1756
T vcvttps2dq_ymm, vin_56, vexp_29 ; ecx 1757
T vcvttps2dq_ymm, vin_57, vexp_33 ; ecx 1758
T vcvttps2dq_ymm, vin_58, vexp_28 ; ecx 1759
T vcvttps2dq_ymm, vin_59, vexp_31 ; ecx 1760
T vcvtpd2dq_xmm, vin_10, vexp_139 ; ecx 1761
T vcvtpd2dq_xmm, vin_11, vexp_8 ; ecx 1762
T vcvtpd2dq_xmm, vin_12, vexp_8 ; ecx 1763
T vcvtpd2dq_xmm, vin_13, vexp_13 ; ecx 1764
T vcvtpd2dq_xmm, vin_14, vexp_9 ; ecx 1765
T vcvtpd2dq_xmm, vin_15, vexp_9 ; ecx 1766
T vcvtpd2dq_xmm, vin_16, vexp_9 ; ecx 1767
T vcvtpd2dq_xmm, vin_17, vexp_9 ; ecx 1768
T vcvtpd2dq_xmm, vin_18, vexp_9 ; ecx 1769
T vcvtpd2dq_xmm, vin_19, vexp_9 ; ecx 1770
T vcvtpd2dq_xmm, vin_20, vexp_9 ; ecx 1771
T vcvtpd2dq_xmm, vin_21, vexp_9 ; ecx 1772
T vcvtpd2dq_xmm, vin_22, vexp_10 ; ecx 1773
T vcvtpd2dq_xmm, vin_23, vexp_15 ; ecx 1774
T vcvtpd2dq_xmm, vin_24, vexp_140 ; ecx 1775
T vcvtpd2dq_xmm, vin_25, vexp_8 ; ecx 1776
T vcvtpd2dq_xmm, vin_26, vexp_8 ; ecx 1777
T vcvtpd2dq_xmm, vin_27, vexp_9 ; ecx 1778
T vcvtpd2dq_xmm, vin_28, vexp_9 ; ecx 1779
T vcvtpd2dq_xmm, vin_29, vexp_9 ; ecx 1780
T vcvtpd2dq_xmm, vin_30, vexp_9 ; ecx 1781
T vcvtpd2dq_xmm, vin_31, vexp_9 ; ecx 1782
T vcvtpd2dq_xmm, vin_32, vexp_9 ; ecx 1783
T vcvtpd2dq_xmm, vin_33, vexp_9 ; ecx 1784
T vcvtpd2dq_xmm, vin_34, vexp_9 ; ecx 1785
T vcvtpd2dq_xmm, vin_35, vexp_9 ; ecx 1786
T vcvtpd2dq_ymm, vin_60, vexp_146 ; ecx 1787
T vcvtpd2dq_ymm, vin_61, vexp_40 ; ecx 1788
T vcvtpd2dq_ymm, vin_62, vexp_1 ; ecx 1789
T vcvtpd2dq_ymm, vin_63, vexp_1 ; ecx 1790
T vcvtpd2dq_ymm, vin_64, vexp_1 ; ecx 1791
T vcvtpd2dq_ymm, vin_65, vexp_1 ; ecx 1792
T vcvtpd2dq_ymm, vin_66, vexp_35 ; ecx 1793
T vcvtpd2dq_ymm, vin_67, vexp_147 ; ecx 1794
T vcvtpd2dq_ymm, vin_68, vexp_42 ; ecx 1795
T vcvtpd2dq_ymm, vin_69, vexp_1 ; ecx 1796
T vcvtpd2dq_ymm, vin_70, vexp_1 ; ecx 1797
T vcvtpd2dq_ymm, vin_71, vexp_1 ; ecx 1798
T vcvtpd2dq_ymm, vin_72, vexp_1 ; ecx 1799
T vcvtpd2dq_ymm, vin_73, vexp_38 ; ecx 1800
T vcvttpd2dq_xmm, vin_10, vexp_14 ; ecx 1801
T vcvttpd2dq_xmm, vin_11, vexp_8 ; ecx 1802
T vcvttpd2dq_xmm, vin_12, vexp_8 ; ecx 1803
T vcvttpd2dq_xmm, vin_13, vexp_13 ; ecx 1804
T vcvttpd2dq_xmm, vin_14, vexp_9 ; ecx 1805
T vcvttpd2dq_xmm, vin_15, vexp_9 ; ecx 1806
T vcvttpd2dq_xmm, vin_16, vexp_9 ; ecx 1807
T vcvttpd2dq_xmm, vin_17, vexp_9 ; ecx 1808
T vcvttpd2dq_xmm, vin_18, vexp_9 ; ecx 1809
T vcvttpd2dq_xmm, vin_19, vexp_9 ; ecx 1810
T vcvttpd2dq_xmm, vin_20, vexp_9 ; ecx 1811
T vcvttpd2dq_xmm, vin_21, vexp_9 ; ecx 1812
T vcvttpd2dq_xmm, vin_22, vexp_10 ; ecx 1813
T vcvttpd2dq_xmm, vin_23, vexp_15 ; ecx 1814
T vcvttpd2dq_xmm, vin_24, vexp_12 ; ecx 1815
T vcvttpd2dq_xmm, vin_25, vexp_8 ; ecx 1816
T vcvttpd2dq_xmm, vin_26, vexp_8 ; ecx 1817
T vcvttpd2dq_xmm, vin_27, vexp_9 ; ecx 1818
T vcvttpd2dq_xmm, vin_28, vexp_9 ; ecx 1819
T vcvttpd2dq_xmm, vin_29, vexp_9 ; ecx 1820
T vcvttpd2dq_xmm, vin_30, vexp_9 ; ecx 1821
T vcvttpd2dq_xmm, vin_31, vexp_9 ; ecx 1822
T vcvttpd2dq_xmm, vin_32, vexp_9 ; ecx 1823
T vcvttpd2dq_xmm, vin_33, vexp_9 ; ecx 1824
T vcvttpd2dq_xmm, vin_34, vexp_9 ; ecx 1825
T vcvttpd2dq_xmm, vin_35, vexp_9 ; ecx 1826
T vcvttpd2dq_ymm, vin_60, vexp_39 ; ecx 1827
T vcvttpd2dq_ymm, vin_61, vexp_40 ; ecx 1828
T vcvttpd2dq_ymm, vin_62, vexp_1 ; ecx 1829
T vcvttpd2dq_ymm, vin_63, vexp_1 ; ecx 1830
T vcvttpd2dq_ymm, vin_64, vexp_1 ; ecx 1831
T vcvttpd2dq_ymm, vin_65, vexp_1 ; ecx 1832
T vcvttpd2dq_ymm, vin_66, vexp_35 ; ecx 1833
T vcvttpd2dq_ymm, vin_67, vexp_41 ; ecx 1834
T vcvttpd2dq_ymm, vin_68, vexp_42 ; ecx 1835
T vcvttpd2dq_ymm, vin_69, vexp_1 ; ecx 1836
T vcvttpd2dq_ymm, vin_70, vexp_1 ; ecx 1837
T vcvttpd2dq_ymm, vin_71, vexp_1 ; ecx 1838
T vcvttpd2dq_ymm, vin_72, vexp_1 ; ecx 1839
T vcvttpd2dq_ymm, vin_73, vexp_38 ; ecx 1840
T roundss_imm4, vin_74, vexp_49 ; ecx 1841
T roundss_imm4, vin_75, vexp_44 ; ecx 1842
T roundss_imm4, vin_76, vexp_49 ; ecx 1843
T roundss_imm4, vin_77, vexp_45 ; ecx 1844
T roundss_imm4, f32_C0200000, vexp_50 ; ecx 1845
T roundss_imm4, vin_78, vexp_51 ; ecx 1846
T roundss_imm4, vin_79, vexp_48 ; ecx 1847
T roundss_imm4, vexp_47, vexp_47 ; ecx 1848
T roundss_imm4, vin_80, vin_80 ; ecx 1849
T roundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 1850
T roundss_imm4, f32_4F000000, f32_4F000000 ; ecx 1851
T roundss_imm4, f32_5F000000, f32_5F000000 ; ecx 1852
T roundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 1853
T roundss_imm4, f32_7F800000, f32_7F800000 ; ecx 1854
T roundss_imm4, f32_FF800000, f32_FF800000 ; ecx 1855
T roundsd_imm4, vin_81, vexp_61 ; ecx 1856
T roundsd_imm4, vin_82, vexp_56 ; ecx 1857
T roundsd_imm4, vin_83, vexp_61 ; ecx 1858
T roundsd_imm4, vin_84, vexp_57 ; ecx 1859
T roundsd_imm4, f64_C004000000000000, vexp_62 ; ecx 1860
T roundsd_imm4, vin_85, vexp_63 ; ecx 1861
T roundsd_imm4, vin_86, vexp_60 ; ecx 1862
T roundsd_imm4, vexp_59, vexp_59 ; ecx 1863
T roundsd_imm4, vin_87, vin_87 ; ecx 1864
T roundsd_imm4, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 1865
T roundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 1866
T roundsd_imm4, f64_C1E0000000100000, f64_C1E0000000200000 ; ecx 1867
T roundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 1868
T roundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 1869
T roundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 1870
T roundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 1871
T roundps_imm4, vin_88, vexp_71 ; ecx 1872
T roundps_imm4, vin_89, vexp_72 ; ecx 1873
T roundps_imm4, vin_90, vin_90 ; ecx 1874
T roundps_imm4, vin_91, vin_91 ; ecx 1875
T roundps_imm4, vin_92, vexp_73 ; ecx 1876
T roundps_imm4, vin_93, vexp_74 ; ecx 1877
T roundps_imm4, vin_94, vin_94 ; ecx 1878
T roundps_imm4, vin_95, vin_95 ; ecx 1879
T roundpd_imm4, vin_96, vexp_61 ; ecx 1880
T roundpd_imm4, vin_97, vexp_91 ; ecx 1881
T roundpd_imm4, vin_98, vexp_92 ; ecx 1882
T roundpd_imm4, vin_99, vexp_83 ; ecx 1883
T roundpd_imm4, vin_100, vexp_93 ; ecx 1884
T roundpd_imm4, vin_101, vexp_94 ; ecx 1885
T roundpd_imm4, vin_102, vin_102 ; ecx 1886
T roundpd_imm4, vin_20, vin_20 ; ecx 1887
T roundpd_imm4, vin_103, vexp_95 ; ecx 1888
T roundpd_imm4, vin_104, vexp_96 ; ecx 1889
T roundpd_imm4, vin_105, vexp_97 ; ecx 1890
T roundpd_imm4, vin_106, vexp_98 ; ecx 1891
T roundpd_imm4, vin_107, vin_107 ; ecx 1892
T roundpd_imm4, vin_108, vexp_99 ; ecx 1893
T roundpd_imm4, vin_109, vexp_100 ; ecx 1894
T roundpd_imm4, vin_110, vin_110 ; ecx 1895
T roundpd_imm4, vin_111, vin_111 ; ecx 1896
T vroundss_imm4, vin_74, vexp_49 ; ecx 1897
T vroundss_imm4, vin_75, vexp_44 ; ecx 1898
T vroundss_imm4, vin_76, vexp_49 ; ecx 1899
T vroundss_imm4, vin_77, vexp_45 ; ecx 1900
T vroundss_imm4, f32_C0200000, vexp_50 ; ecx 1901
T vroundss_imm4, vin_78, vexp_51 ; ecx 1902
T vroundss_imm4, vin_79, vexp_48 ; ecx 1903
T vroundss_imm4, vexp_47, vexp_47 ; ecx 1904
T vroundss_imm4, vin_80, vin_80 ; ecx 1905
T vroundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 1906
T vroundss_imm4, f32_4F000000, f32_4F000000 ; ecx 1907
T vroundss_imm4, f32_5F000000, f32_5F000000 ; ecx 1908
T vroundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 1909
T vroundss_imm4, f32_7F800000, f32_7F800000 ; ecx 1910
T vroundss_imm4, f32_FF800000, f32_FF800000 ; ecx 1911
T vroundsd_imm4, vin_81, vexp_61 ; ecx 1912
T vroundsd_imm4, vin_82, vexp_56 ; ecx 1913
T vroundsd_imm4, vin_83, vexp_61 ; ecx 1914
T vroundsd_imm4, vin_84, vexp_57 ; ecx 1915
T vroundsd_imm4, f64_C004000000000000, vexp_62 ; ecx 1916
T vroundsd_imm4, vin_85, vexp_63 ; ecx 1917
T vroundsd_imm4, vin_86, vexp_60 ; ecx 1918
T vroundsd_imm4, vexp_59, vexp_59 ; ecx 1919
T vroundsd_imm4, vin_87, vin_87 ; ecx 1920
T vroundsd_imm4, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 1921
T vroundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 1922
T vroundsd_imm4, f64_C1E0000000100000, f64_C1E0000000200000 ; ecx 1923
T vroundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 1924
T vroundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 1925
T vroundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 1926
T vroundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 1927
T vroundps_xmm_imm4, vin_88, vexp_71 ; ecx 1928
T vroundps_xmm_imm4, vin_89, vexp_72 ; ecx 1929
T vroundps_xmm_imm4, vin_90, vin_90 ; ecx 1930
T vroundps_xmm_imm4, vin_91, vin_91 ; ecx 1931
T vroundps_xmm_imm4, vin_92, vexp_73 ; ecx 1932
T vroundps_xmm_imm4, vin_93, vexp_74 ; ecx 1933
T vroundps_xmm_imm4, vin_94, vin_94 ; ecx 1934
T vroundps_xmm_imm4, vin_95, vin_95 ; ecx 1935
T vroundps_ymm_imm4, vin_112, vexp_110 ; ecx 1936
T vroundps_ymm_imm4, vin_113, vin_113 ; ecx 1937
T vroundps_ymm_imm4, vin_114, vexp_111 ; ecx 1938
T vroundps_ymm_imm4, vin_115, vin_115 ; ecx 1939
T vroundpd_xmm_imm4, vin_96, vexp_61 ; ecx 1940
T vroundpd_xmm_imm4, vin_97, vexp_91 ; ecx 1941
T vroundpd_xmm_imm4, vin_98, vexp_92 ; ecx 1942
T vroundpd_xmm_imm4, vin_99, vexp_83 ; ecx 1943
T vroundpd_xmm_imm4, vin_100, vexp_93 ; ecx 1944
T vroundpd_xmm_imm4, vin_101, vexp_94 ; ecx 1945
T vroundpd_xmm_imm4, vin_102, vin_102 ; ecx 1946
T vroundpd_xmm_imm4, vin_20, vin_20 ; ecx 1947
T vroundpd_xmm_imm4, vin_103, vexp_95 ; ecx 1948
T vroundpd_xmm_imm4, vin_104, vexp_96 ; ecx 1949
T vroundpd_xmm_imm4, vin_105, vexp_97 ; ecx 1950
T vroundpd_xmm_imm4, vin_106, vexp_98 ; ecx 1951
T vroundpd_xmm_imm4, vin_107, vin_107 ; ecx 1952
T vroundpd_xmm_imm4, vin_108, vexp_99 ; ecx 1953
T vroundpd_xmm_imm4, vin_109, vexp_100 ; ecx 1954
T vroundpd_xmm_imm4, vin_110, vin_110 ; ecx 1955
T vroundpd_xmm_imm4, vin_111, vin_111 ; ecx 1956
T vroundpd_ymm_imm4, vin_116, vexp_123 ; ecx 1957
T vroundpd_ymm_imm4, vin_117, vexp_124 ; ecx 1958
T vroundpd_ymm_imm4, vin_118, vexp_125 ; ecx 1959
T vroundpd_ymm_imm4, vin_119, vin_119 ; ecx 1960
T vroundpd_ymm_imm4, vin_120, vexp_126 ; ecx 1961
T vroundpd_ymm_imm4, vin_121, vexp_127 ; ecx 1962
T vroundpd_ymm_imm4, vin_122, vexp_128 ; ecx 1963
T vroundpd_ymm_imm4, vin_123, vexp_129 ; ecx 1964
T vroundpd_ymm_imm4, vin_124, vin_124 ; ecx 1965
ldmxcsr [rel mxcsr_ru]
T cvtss2si_r32, f32_3FC00000, r32_00000002 ; ecx 1966
T cvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 1967
T cvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1968
T cvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 1969
T cvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 1970
T cvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 1971
T cvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 1972
T cvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 1973
T cvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 1974
T cvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 1975
T cvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 1976
T cvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 1977
T cvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 1978
T cvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 1979
T cvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 1980
T cvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 1981
T cvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 1982
T cvtss2si_r64, f32_3FC00000, r32_00000002 ; ecx 1983
T cvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 1984
T cvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 1985
T cvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 1986
T cvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 1987
T cvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 1988
T cvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 1989
T cvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 1990
T cvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 1991
T cvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 1992
T cvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 1993
T cvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 1994
T cvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 1995
T cvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 1996
T cvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 1997
T cvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 1998
T cvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 1999
T cvtsd2si_r32, f64_3FF8000000000000, r32_00000002 ; ecx 2000
T cvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2001
T cvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2002
T cvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_80000000 ; ecx 2003
T cvtsd2si_r32, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 2004
T cvtsd2si_r32, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 2005
T cvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 2006
T cvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2007
T cvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2008
T cvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2009
T cvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2010
T cvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2011
T cvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2012
T cvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2013
T cvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2014
T cvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2015
T cvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2016
T cvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2017
T cvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2018
T cvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2019
T cvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2020
T cvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2021
T cvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2022
T cvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2023
T cvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2024
T cvtsd2si_r64, f64_3FF8000000000000, r32_00000002 ; ecx 2025
T cvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2026
T cvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2027
T cvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_80000000 ; ecx 2028
T cvtsd2si_r64, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 2029
T cvtsd2si_r64, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 2030
T cvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 2031
T cvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2032
T cvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2033
T cvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2034
T cvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2035
T cvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2036
T cvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2037
T cvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2038
T cvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2039
T cvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2040
T cvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2041
T cvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2042
T cvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2043
T cvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2044
T cvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2045
T cvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2046
T cvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2047
T cvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2048
T cvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2049
T cvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2050
T cvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2051
T cvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2052
T cvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 2053
T cvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 2054
T cvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 2055
T cvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2056
T cvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 2057
T cvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 2058
T cvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 2059
T cvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2060
T cvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2061
T cvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 2062
T cvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 2063
T cvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2064
T cvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2065
T cvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 2066
T cvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2067
T cvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2068
T cvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2069
T cvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 2070
T cvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2071
T cvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2072
T cvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2073
T cvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2074
T cvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2075
T cvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2076
T cvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2077
T cvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2078
T cvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2079
T cvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2080
T cvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2081
T cvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2082
T cvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2083
T cvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2084
T cvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2085
T cvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2086
T cvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2087
T cvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2088
T cvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2089
T cvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2090
T cvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2091
T cvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2092
T cvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2093
T cvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2094
T cvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2095
T cvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2096
T cvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2097
T cvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2098
T cvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2099
T cvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2100
T cvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2101
T cvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2102
T cvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2103
T cvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2104
T cvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2105
T cvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2106
T cvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2107
T cvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2108
T cvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 2109
T cvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2110
T cvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2111
T cvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2112
T cvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2113
T cvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2114
T cvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2115
T cvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2116
T cvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2117
T cvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2118
T cvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2119
T cvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2120
T cvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2121
T cvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2122
T cvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2123
T cvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2124
T cvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2125
T cvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2126
T cvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2127
T cvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2128
T cvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2129
T cvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2130
T cvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2131
T cvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2132
T cvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2133
T vcvtss2si_r32, f32_3FC00000, r32_00000002 ; ecx 2134
T vcvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2135
T vcvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2136
T vcvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 2137
T vcvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 2138
T vcvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 2139
T vcvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2140
T vcvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 2141
T vcvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 2142
T vcvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 2143
T vcvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2144
T vcvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2145
T vcvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 2146
T vcvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 2147
T vcvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2148
T vcvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2149
T vcvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 2150
T vcvtss2si_r64, f32_3FC00000, r32_00000002 ; ecx 2151
T vcvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2152
T vcvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2153
T vcvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 2154
T vcvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2155
T vcvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2156
T vcvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2157
T vcvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2158
T vcvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2159
T vcvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2160
T vcvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2161
T vcvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2162
T vcvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2163
T vcvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2164
T vcvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2165
T vcvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2166
T vcvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2167
T vcvtsd2si_r32, f64_3FF8000000000000, r32_00000002 ; ecx 2168
T vcvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2169
T vcvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2170
T vcvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_80000000 ; ecx 2171
T vcvtsd2si_r32, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 2172
T vcvtsd2si_r32, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 2173
T vcvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 2174
T vcvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2175
T vcvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2176
T vcvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2177
T vcvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2178
T vcvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2179
T vcvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2180
T vcvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2181
T vcvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2182
T vcvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2183
T vcvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2184
T vcvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2185
T vcvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2186
T vcvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2187
T vcvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2188
T vcvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2189
T vcvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2190
T vcvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2191
T vcvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2192
T vcvtsd2si_r64, f64_3FF8000000000000, r32_00000002 ; ecx 2193
T vcvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2194
T vcvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2195
T vcvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_80000000 ; ecx 2196
T vcvtsd2si_r64, f64_41DFFFFFFFE00000, r32_80000000 ; ecx 2197
T vcvtsd2si_r64, f64_41DFFFFFFFE66666, r32_80000000 ; ecx 2198
T vcvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_80000000 ; ecx 2199
T vcvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2200
T vcvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2201
T vcvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2202
T vcvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2203
T vcvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2204
T vcvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2205
T vcvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2206
T vcvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2207
T vcvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2208
T vcvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2209
T vcvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2210
T vcvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2211
T vcvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2212
T vcvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2213
T vcvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2214
T vcvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2215
T vcvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2216
T vcvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2217
T vcvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2218
T vcvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2219
T vcvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2220
T vcvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 2221
T vcvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 2222
T vcvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 2223
T vcvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2224
T vcvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 2225
T vcvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 2226
T vcvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 2227
T vcvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2228
T vcvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2229
T vcvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 2230
T vcvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 2231
T vcvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2232
T vcvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2233
T vcvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 2234
T vcvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2235
T vcvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2236
T vcvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2237
T vcvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 2238
T vcvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2239
T vcvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2240
T vcvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2241
T vcvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2242
T vcvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2243
T vcvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2244
T vcvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2245
T vcvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2246
T vcvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2247
T vcvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2248
T vcvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2249
T vcvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2250
T vcvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2251
T vcvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2252
T vcvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2253
T vcvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2254
T vcvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2255
T vcvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2256
T vcvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2257
T vcvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2258
T vcvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2259
T vcvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2260
T vcvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2261
T vcvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2262
T vcvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2263
T vcvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2264
T vcvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2265
T vcvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2266
T vcvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2267
T vcvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2268
T vcvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2269
T vcvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2270
T vcvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2271
T vcvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2272
T vcvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2273
T vcvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2274
T vcvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2275
T vcvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2276
T vcvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 2277
T vcvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2278
T vcvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2279
T vcvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2280
T vcvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2281
T vcvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2282
T vcvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2283
T vcvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2284
T vcvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2285
T vcvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2286
T vcvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2287
T vcvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2288
T vcvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2289
T vcvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2290
T vcvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2291
T vcvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2292
T vcvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2293
T vcvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2294
T vcvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2295
T vcvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2296
T vcvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2297
T vcvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2298
T vcvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2299
T vcvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2300
T vcvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2301
T cvtps2dq, vin_0, vexp_0 ; ecx 2302
T cvtps2dq, vin_1, vexp_1 ; ecx 2303
T cvtps2dq, vin_2, vexp_1 ; ecx 2304
T cvtps2dq, vin_3, vexp_1 ; ecx 2305
T cvtps2dq, vin_4, vexp_2 ; ecx 2306
T cvtps2dq, vin_5, vexp_3 ; ecx 2307
T cvtps2dq, vin_6, vexp_1 ; ecx 2308
T cvtps2dq, vin_7, vexp_1 ; ecx 2309
T cvtps2dq, vin_8, vexp_1 ; ecx 2310
T cvtps2dq, vin_9, vexp_4 ; ecx 2311
T cvttps2dq, vin_0, vexp_5 ; ecx 2312
T cvttps2dq, vin_1, vexp_1 ; ecx 2313
T cvttps2dq, vin_2, vexp_1 ; ecx 2314
T cvttps2dq, vin_3, vexp_1 ; ecx 2315
T cvttps2dq, vin_4, vexp_2 ; ecx 2316
T cvttps2dq, vin_5, vexp_6 ; ecx 2317
T cvttps2dq, vin_6, vexp_1 ; ecx 2318
T cvttps2dq, vin_7, vexp_1 ; ecx 2319
T cvttps2dq, vin_8, vexp_1 ; ecx 2320
T cvttps2dq, vin_9, vexp_4 ; ecx 2321
T cvtpd2dq, vin_10, vexp_7 ; ecx 2322
T cvtpd2dq, vin_11, vexp_13 ; ecx 2323
T cvtpd2dq, vin_12, vexp_9 ; ecx 2324
T cvtpd2dq, vin_13, vexp_9 ; ecx 2325
T cvtpd2dq, vin_14, vexp_9 ; ecx 2326
T cvtpd2dq, vin_15, vexp_9 ; ecx 2327
T cvtpd2dq, vin_16, vexp_9 ; ecx 2328
T cvtpd2dq, vin_17, vexp_9 ; ecx 2329
T cvtpd2dq, vin_18, vexp_9 ; ecx 2330
T cvtpd2dq, vin_19, vexp_9 ; ecx 2331
T cvtpd2dq, vin_20, vexp_9 ; ecx 2332
T cvtpd2dq, vin_21, vexp_9 ; ecx 2333
T cvtpd2dq, vin_22, vexp_10 ; ecx 2334
T cvtpd2dq, vin_23, vexp_11 ; ecx 2335
T cvtpd2dq, vin_24, vexp_12 ; ecx 2336
T cvtpd2dq, vin_25, vexp_9 ; ecx 2337
T cvtpd2dq, vin_26, vexp_9 ; ecx 2338
T cvtpd2dq, vin_27, vexp_9 ; ecx 2339
T cvtpd2dq, vin_28, vexp_9 ; ecx 2340
T cvtpd2dq, vin_29, vexp_9 ; ecx 2341
T cvtpd2dq, vin_30, vexp_9 ; ecx 2342
T cvtpd2dq, vin_31, vexp_9 ; ecx 2343
T cvtpd2dq, vin_32, vexp_9 ; ecx 2344
T cvtpd2dq, vin_33, vexp_9 ; ecx 2345
T cvtpd2dq, vin_34, vexp_9 ; ecx 2346
T cvtpd2dq, vin_35, vexp_9 ; ecx 2347
T cvttpd2dq, vin_10, vexp_14 ; ecx 2348
T cvttpd2dq, vin_11, vexp_8 ; ecx 2349
T cvttpd2dq, vin_12, vexp_8 ; ecx 2350
T cvttpd2dq, vin_13, vexp_13 ; ecx 2351
T cvttpd2dq, vin_14, vexp_9 ; ecx 2352
T cvttpd2dq, vin_15, vexp_9 ; ecx 2353
T cvttpd2dq, vin_16, vexp_9 ; ecx 2354
T cvttpd2dq, vin_17, vexp_9 ; ecx 2355
T cvttpd2dq, vin_18, vexp_9 ; ecx 2356
T cvttpd2dq, vin_19, vexp_9 ; ecx 2357
T cvttpd2dq, vin_20, vexp_9 ; ecx 2358
T cvttpd2dq, vin_21, vexp_9 ; ecx 2359
T cvttpd2dq, vin_22, vexp_10 ; ecx 2360
T cvttpd2dq, vin_23, vexp_15 ; ecx 2361
T cvttpd2dq, vin_24, vexp_12 ; ecx 2362
T cvttpd2dq, vin_25, vexp_8 ; ecx 2363
T cvttpd2dq, vin_26, vexp_8 ; ecx 2364
T cvttpd2dq, vin_27, vexp_9 ; ecx 2365
T cvttpd2dq, vin_28, vexp_9 ; ecx 2366
T cvttpd2dq, vin_29, vexp_9 ; ecx 2367
T cvttpd2dq, vin_30, vexp_9 ; ecx 2368
T cvttpd2dq, vin_31, vexp_9 ; ecx 2369
T cvttpd2dq, vin_32, vexp_9 ; ecx 2370
T cvttpd2dq, vin_33, vexp_9 ; ecx 2371
T cvttpd2dq, vin_34, vexp_9 ; ecx 2372
T cvttpd2dq, vin_35, vexp_9 ; ecx 2373
T cvtps2pi, vin_36, vexp_16 ; ecx 2374
T cvtps2pi, vin_37, vexp_17 ; ecx 2375
T cvtps2pi, vin_38, vexp_18 ; ecx 2376
T cvtps2pi, vin_39, vexp_18 ; ecx 2377
T cvtps2pi, vin_40, vexp_18 ; ecx 2378
T cvtps2pi, vin_41, vexp_18 ; ecx 2379
T cvtps2pi, vin_42, vexp_18 ; ecx 2380
T cvtps2pi, vin_43, vexp_18 ; ecx 2381
T cvtps2pi, vin_44, vexp_19 ; ecx 2382
T cvtps2pi, vin_45, vexp_20 ; ecx 2383
T cvtps2pi, vin_46, vexp_21 ; ecx 2384
T cvtps2pi, vin_47, vexp_18 ; ecx 2385
T cvtps2pi, vin_48, vexp_18 ; ecx 2386
T cvtps2pi, vin_49, vexp_18 ; ecx 2387
T cvtps2pi, vin_50, vexp_18 ; ecx 2388
T cvtps2pi, vin_51, vexp_18 ; ecx 2389
T cvtps2pi, vin_52, vexp_18 ; ecx 2390
T cvtps2pi, vin_53, vexp_18 ; ecx 2391
T cvttps2pi, vin_36, vexp_22 ; ecx 2392
T cvttps2pi, vin_37, vexp_17 ; ecx 2393
T cvttps2pi, vin_38, vexp_18 ; ecx 2394
T cvttps2pi, vin_39, vexp_18 ; ecx 2395
T cvttps2pi, vin_40, vexp_18 ; ecx 2396
T cvttps2pi, vin_41, vexp_18 ; ecx 2397
T cvttps2pi, vin_42, vexp_18 ; ecx 2398
T cvttps2pi, vin_43, vexp_18 ; ecx 2399
T cvttps2pi, vin_44, vexp_19 ; ecx 2400
T cvttps2pi, vin_45, vexp_23 ; ecx 2401
T cvttps2pi, vin_46, vexp_21 ; ecx 2402
T cvttps2pi, vin_47, vexp_18 ; ecx 2403
T cvttps2pi, vin_48, vexp_18 ; ecx 2404
T cvttps2pi, vin_49, vexp_18 ; ecx 2405
T cvttps2pi, vin_50, vexp_18 ; ecx 2406
T cvttps2pi, vin_51, vexp_18 ; ecx 2407
T cvttps2pi, vin_52, vexp_18 ; ecx 2408
T cvttps2pi, vin_53, vexp_18 ; ecx 2409
T cvtpd2pi, vin_10, vexp_16 ; ecx 2410
T cvtpd2pi, vin_11, vexp_26 ; ecx 2411
T cvtpd2pi, vin_12, vexp_18 ; ecx 2412
T cvtpd2pi, vin_13, vexp_18 ; ecx 2413
T cvtpd2pi, vin_14, vexp_18 ; ecx 2414
T cvtpd2pi, vin_15, vexp_18 ; ecx 2415
T cvtpd2pi, vin_16, vexp_18 ; ecx 2416
T cvtpd2pi, vin_17, vexp_18 ; ecx 2417
T cvtpd2pi, vin_18, vexp_18 ; ecx 2418
T cvtpd2pi, vin_19, vexp_18 ; ecx 2419
T cvtpd2pi, vin_20, vexp_18 ; ecx 2420
T cvtpd2pi, vin_21, vexp_18 ; ecx 2421
T cvtpd2pi, vin_22, vexp_19 ; ecx 2422
T cvtpd2pi, vin_23, vexp_20 ; ecx 2423
T cvtpd2pi, vin_24, vexp_25 ; ecx 2424
T cvtpd2pi, vin_25, vexp_18 ; ecx 2425
T cvtpd2pi, vin_26, vexp_18 ; ecx 2426
T cvtpd2pi, vin_27, vexp_18 ; ecx 2427
T cvtpd2pi, vin_28, vexp_18 ; ecx 2428
T cvtpd2pi, vin_29, vexp_18 ; ecx 2429
T cvtpd2pi, vin_30, vexp_18 ; ecx 2430
T cvtpd2pi, vin_31, vexp_18 ; ecx 2431
T cvtpd2pi, vin_32, vexp_18 ; ecx 2432
T cvtpd2pi, vin_33, vexp_18 ; ecx 2433
T cvtpd2pi, vin_34, vexp_18 ; ecx 2434
T cvtpd2pi, vin_35, vexp_18 ; ecx 2435
T cvttpd2pi, vin_10, vexp_22 ; ecx 2436
T cvttpd2pi, vin_11, vexp_24 ; ecx 2437
T cvttpd2pi, vin_12, vexp_24 ; ecx 2438
T cvttpd2pi, vin_13, vexp_26 ; ecx 2439
T cvttpd2pi, vin_14, vexp_18 ; ecx 2440
T cvttpd2pi, vin_15, vexp_18 ; ecx 2441
T cvttpd2pi, vin_16, vexp_18 ; ecx 2442
T cvttpd2pi, vin_17, vexp_18 ; ecx 2443
T cvttpd2pi, vin_18, vexp_18 ; ecx 2444
T cvttpd2pi, vin_19, vexp_18 ; ecx 2445
T cvttpd2pi, vin_20, vexp_18 ; ecx 2446
T cvttpd2pi, vin_21, vexp_18 ; ecx 2447
T cvttpd2pi, vin_22, vexp_19 ; ecx 2448
T cvttpd2pi, vin_23, vexp_23 ; ecx 2449
T cvttpd2pi, vin_24, vexp_25 ; ecx 2450
T cvttpd2pi, vin_25, vexp_24 ; ecx 2451
T cvttpd2pi, vin_26, vexp_24 ; ecx 2452
T cvttpd2pi, vin_27, vexp_18 ; ecx 2453
T cvttpd2pi, vin_28, vexp_18 ; ecx 2454
T cvttpd2pi, vin_29, vexp_18 ; ecx 2455
T cvttpd2pi, vin_30, vexp_18 ; ecx 2456
T cvttpd2pi, vin_31, vexp_18 ; ecx 2457
T cvttpd2pi, vin_32, vexp_18 ; ecx 2458
T cvttpd2pi, vin_33, vexp_18 ; ecx 2459
T cvttpd2pi, vin_34, vexp_18 ; ecx 2460
T cvttpd2pi, vin_35, vexp_18 ; ecx 2461
T vcvtps2dq_xmm, vin_0, vexp_0 ; ecx 2462
T vcvtps2dq_xmm, vin_1, vexp_1 ; ecx 2463
T vcvtps2dq_xmm, vin_2, vexp_1 ; ecx 2464
T vcvtps2dq_xmm, vin_3, vexp_1 ; ecx 2465
T vcvtps2dq_xmm, vin_4, vexp_2 ; ecx 2466
T vcvtps2dq_xmm, vin_5, vexp_3 ; ecx 2467
T vcvtps2dq_xmm, vin_6, vexp_1 ; ecx 2468
T vcvtps2dq_xmm, vin_7, vexp_1 ; ecx 2469
T vcvtps2dq_xmm, vin_8, vexp_1 ; ecx 2470
T vcvtps2dq_xmm, vin_9, vexp_4 ; ecx 2471
T vcvtps2dq_ymm, vin_54, vexp_27 ; ecx 2472
T vcvtps2dq_ymm, vin_55, vexp_28 ; ecx 2473
T vcvtps2dq_ymm, vin_56, vexp_29 ; ecx 2474
T vcvtps2dq_ymm, vin_57, vexp_30 ; ecx 2475
T vcvtps2dq_ymm, vin_58, vexp_28 ; ecx 2476
T vcvtps2dq_ymm, vin_59, vexp_31 ; ecx 2477
T vcvttps2dq_xmm, vin_0, vexp_5 ; ecx 2478
T vcvttps2dq_xmm, vin_1, vexp_1 ; ecx 2479
T vcvttps2dq_xmm, vin_2, vexp_1 ; ecx 2480
T vcvttps2dq_xmm, vin_3, vexp_1 ; ecx 2481
T vcvttps2dq_xmm, vin_4, vexp_2 ; ecx 2482
T vcvttps2dq_xmm, vin_5, vexp_6 ; ecx 2483
T vcvttps2dq_xmm, vin_6, vexp_1 ; ecx 2484
T vcvttps2dq_xmm, vin_7, vexp_1 ; ecx 2485
T vcvttps2dq_xmm, vin_8, vexp_1 ; ecx 2486
T vcvttps2dq_xmm, vin_9, vexp_4 ; ecx 2487
T vcvttps2dq_ymm, vin_54, vexp_32 ; ecx 2488
T vcvttps2dq_ymm, vin_55, vexp_28 ; ecx 2489
T vcvttps2dq_ymm, vin_56, vexp_29 ; ecx 2490
T vcvttps2dq_ymm, vin_57, vexp_33 ; ecx 2491
T vcvttps2dq_ymm, vin_58, vexp_28 ; ecx 2492
T vcvttps2dq_ymm, vin_59, vexp_31 ; ecx 2493
T vcvtpd2dq_xmm, vin_10, vexp_7 ; ecx 2494
T vcvtpd2dq_xmm, vin_11, vexp_13 ; ecx 2495
T vcvtpd2dq_xmm, vin_12, vexp_9 ; ecx 2496
T vcvtpd2dq_xmm, vin_13, vexp_9 ; ecx 2497
T vcvtpd2dq_xmm, vin_14, vexp_9 ; ecx 2498
T vcvtpd2dq_xmm, vin_15, vexp_9 ; ecx 2499
T vcvtpd2dq_xmm, vin_16, vexp_9 ; ecx 2500
T vcvtpd2dq_xmm, vin_17, vexp_9 ; ecx 2501
T vcvtpd2dq_xmm, vin_18, vexp_9 ; ecx 2502
T vcvtpd2dq_xmm, vin_19, vexp_9 ; ecx 2503
T vcvtpd2dq_xmm, vin_20, vexp_9 ; ecx 2504
T vcvtpd2dq_xmm, vin_21, vexp_9 ; ecx 2505
T vcvtpd2dq_xmm, vin_22, vexp_10 ; ecx 2506
T vcvtpd2dq_xmm, vin_23, vexp_11 ; ecx 2507
T vcvtpd2dq_xmm, vin_24, vexp_12 ; ecx 2508
T vcvtpd2dq_xmm, vin_25, vexp_9 ; ecx 2509
T vcvtpd2dq_xmm, vin_26, vexp_9 ; ecx 2510
T vcvtpd2dq_xmm, vin_27, vexp_9 ; ecx 2511
T vcvtpd2dq_xmm, vin_28, vexp_9 ; ecx 2512
T vcvtpd2dq_xmm, vin_29, vexp_9 ; ecx 2513
T vcvtpd2dq_xmm, vin_30, vexp_9 ; ecx 2514
T vcvtpd2dq_xmm, vin_31, vexp_9 ; ecx 2515
T vcvtpd2dq_xmm, vin_32, vexp_9 ; ecx 2516
T vcvtpd2dq_xmm, vin_33, vexp_9 ; ecx 2517
T vcvtpd2dq_xmm, vin_34, vexp_9 ; ecx 2518
T vcvtpd2dq_xmm, vin_35, vexp_9 ; ecx 2519
T vcvtpd2dq_ymm, vin_60, vexp_148 ; ecx 2520
T vcvtpd2dq_ymm, vin_61, vexp_1 ; ecx 2521
T vcvtpd2dq_ymm, vin_62, vexp_1 ; ecx 2522
T vcvtpd2dq_ymm, vin_63, vexp_1 ; ecx 2523
T vcvtpd2dq_ymm, vin_64, vexp_1 ; ecx 2524
T vcvtpd2dq_ymm, vin_65, vexp_1 ; ecx 2525
T vcvtpd2dq_ymm, vin_66, vexp_35 ; ecx 2526
T vcvtpd2dq_ymm, vin_67, vexp_36 ; ecx 2527
T vcvtpd2dq_ymm, vin_68, vexp_1 ; ecx 2528
T vcvtpd2dq_ymm, vin_69, vexp_1 ; ecx 2529
T vcvtpd2dq_ymm, vin_70, vexp_1 ; ecx 2530
T vcvtpd2dq_ymm, vin_71, vexp_1 ; ecx 2531
T vcvtpd2dq_ymm, vin_72, vexp_1 ; ecx 2532
T vcvtpd2dq_ymm, vin_73, vexp_38 ; ecx 2533
T vcvttpd2dq_xmm, vin_10, vexp_14 ; ecx 2534
T vcvttpd2dq_xmm, vin_11, vexp_8 ; ecx 2535
T vcvttpd2dq_xmm, vin_12, vexp_8 ; ecx 2536
T vcvttpd2dq_xmm, vin_13, vexp_13 ; ecx 2537
T vcvttpd2dq_xmm, vin_14, vexp_9 ; ecx 2538
T vcvttpd2dq_xmm, vin_15, vexp_9 ; ecx 2539
T vcvttpd2dq_xmm, vin_16, vexp_9 ; ecx 2540
T vcvttpd2dq_xmm, vin_17, vexp_9 ; ecx 2541
T vcvttpd2dq_xmm, vin_18, vexp_9 ; ecx 2542
T vcvttpd2dq_xmm, vin_19, vexp_9 ; ecx 2543
T vcvttpd2dq_xmm, vin_20, vexp_9 ; ecx 2544
T vcvttpd2dq_xmm, vin_21, vexp_9 ; ecx 2545
T vcvttpd2dq_xmm, vin_22, vexp_10 ; ecx 2546
T vcvttpd2dq_xmm, vin_23, vexp_15 ; ecx 2547
T vcvttpd2dq_xmm, vin_24, vexp_12 ; ecx 2548
T vcvttpd2dq_xmm, vin_25, vexp_8 ; ecx 2549
T vcvttpd2dq_xmm, vin_26, vexp_8 ; ecx 2550
T vcvttpd2dq_xmm, vin_27, vexp_9 ; ecx 2551
T vcvttpd2dq_xmm, vin_28, vexp_9 ; ecx 2552
T vcvttpd2dq_xmm, vin_29, vexp_9 ; ecx 2553
T vcvttpd2dq_xmm, vin_30, vexp_9 ; ecx 2554
T vcvttpd2dq_xmm, vin_31, vexp_9 ; ecx 2555
T vcvttpd2dq_xmm, vin_32, vexp_9 ; ecx 2556
T vcvttpd2dq_xmm, vin_33, vexp_9 ; ecx 2557
T vcvttpd2dq_xmm, vin_34, vexp_9 ; ecx 2558
T vcvttpd2dq_xmm, vin_35, vexp_9 ; ecx 2559
T vcvttpd2dq_ymm, vin_60, vexp_39 ; ecx 2560
T vcvttpd2dq_ymm, vin_61, vexp_40 ; ecx 2561
T vcvttpd2dq_ymm, vin_62, vexp_1 ; ecx 2562
T vcvttpd2dq_ymm, vin_63, vexp_1 ; ecx 2563
T vcvttpd2dq_ymm, vin_64, vexp_1 ; ecx 2564
T vcvttpd2dq_ymm, vin_65, vexp_1 ; ecx 2565
T vcvttpd2dq_ymm, vin_66, vexp_35 ; ecx 2566
T vcvttpd2dq_ymm, vin_67, vexp_41 ; ecx 2567
T vcvttpd2dq_ymm, vin_68, vexp_42 ; ecx 2568
T vcvttpd2dq_ymm, vin_69, vexp_1 ; ecx 2569
T vcvttpd2dq_ymm, vin_70, vexp_1 ; ecx 2570
T vcvttpd2dq_ymm, vin_71, vexp_1 ; ecx 2571
T vcvttpd2dq_ymm, vin_72, vexp_1 ; ecx 2572
T vcvttpd2dq_ymm, vin_73, vexp_38 ; ecx 2573
T roundss_imm4, vin_74, vexp_43 ; ecx 2574
T roundss_imm4, vin_75, vexp_52 ; ecx 2575
T roundss_imm4, vin_76, vexp_43 ; ecx 2576
T roundss_imm4, vin_77, vexp_53 ; ecx 2577
T roundss_imm4, f32_C0200000, vexp_46 ; ecx 2578
T roundss_imm4, vin_78, vexp_47 ; ecx 2579
T roundss_imm4, vin_79, vexp_54 ; ecx 2580
T roundss_imm4, vexp_47, vexp_47 ; ecx 2581
T roundss_imm4, vin_80, vin_80 ; ecx 2582
T roundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 2583
T roundss_imm4, f32_4F000000, f32_4F000000 ; ecx 2584
T roundss_imm4, f32_5F000000, f32_5F000000 ; ecx 2585
T roundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 2586
T roundss_imm4, f32_7F800000, f32_7F800000 ; ecx 2587
T roundss_imm4, f32_FF800000, f32_FF800000 ; ecx 2588
T roundsd_imm4, vin_81, vexp_55 ; ecx 2589
T roundsd_imm4, vin_82, vexp_64 ; ecx 2590
T roundsd_imm4, vin_83, vexp_55 ; ecx 2591
T roundsd_imm4, vin_84, vexp_65 ; ecx 2592
T roundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 2593
T roundsd_imm4, vin_85, vexp_59 ; ecx 2594
T roundsd_imm4, vin_86, vexp_66 ; ecx 2595
T roundsd_imm4, vexp_59, vexp_59 ; ecx 2596
T roundsd_imm4, vin_87, vin_87 ; ecx 2597
T roundsd_imm4, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 2598
T roundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 2599
T roundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 2600
T roundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 2601
T roundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 2602
T roundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 2603
T roundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 2604
T roundps_imm4, vin_88, vexp_75 ; ecx 2605
T roundps_imm4, vin_89, vexp_76 ; ecx 2606
T roundps_imm4, vin_90, vin_90 ; ecx 2607
T roundps_imm4, vin_91, vin_91 ; ecx 2608
T roundps_imm4, vin_92, vexp_77 ; ecx 2609
T roundps_imm4, vin_93, vexp_78 ; ecx 2610
T roundps_imm4, vin_94, vin_94 ; ecx 2611
T roundps_imm4, vin_95, vin_95 ; ecx 2612
T roundpd_imm4, vin_96, vexp_101 ; ecx 2613
T roundpd_imm4, vin_97, vexp_102 ; ecx 2614
T roundpd_imm4, vin_98, vexp_82 ; ecx 2615
T roundpd_imm4, vin_99, vexp_103 ; ecx 2616
T roundpd_imm4, vin_100, vexp_84 ; ecx 2617
T roundpd_imm4, vin_101, vin_27 ; ecx 2618
T roundpd_imm4, vin_102, vin_102 ; ecx 2619
T roundpd_imm4, vin_20, vin_20 ; ecx 2620
T roundpd_imm4, vin_103, vexp_85 ; ecx 2621
T roundpd_imm4, vin_104, vexp_85 ; ecx 2622
T roundpd_imm4, vin_105, vexp_104 ; ecx 2623
T roundpd_imm4, vin_106, vexp_105 ; ecx 2624
T roundpd_imm4, vin_107, vin_107 ; ecx 2625
T roundpd_imm4, vin_108, vexp_89 ; ecx 2626
T roundpd_imm4, vin_109, vexp_90 ; ecx 2627
T roundpd_imm4, vin_110, vin_110 ; ecx 2628
T roundpd_imm4, vin_111, vin_111 ; ecx 2629
T vroundss_imm4, vin_74, vexp_43 ; ecx 2630
T vroundss_imm4, vin_75, vexp_52 ; ecx 2631
T vroundss_imm4, vin_76, vexp_43 ; ecx 2632
T vroundss_imm4, vin_77, vexp_53 ; ecx 2633
T vroundss_imm4, f32_C0200000, vexp_46 ; ecx 2634
T vroundss_imm4, vin_78, vexp_47 ; ecx 2635
T vroundss_imm4, vin_79, vexp_54 ; ecx 2636
T vroundss_imm4, vexp_47, vexp_47 ; ecx 2637
T vroundss_imm4, vin_80, vin_80 ; ecx 2638
T vroundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 2639
T vroundss_imm4, f32_4F000000, f32_4F000000 ; ecx 2640
T vroundss_imm4, f32_5F000000, f32_5F000000 ; ecx 2641
T vroundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 2642
T vroundss_imm4, f32_7F800000, f32_7F800000 ; ecx 2643
T vroundss_imm4, f32_FF800000, f32_FF800000 ; ecx 2644
T vroundsd_imm4, vin_81, vexp_55 ; ecx 2645
T vroundsd_imm4, vin_82, vexp_64 ; ecx 2646
T vroundsd_imm4, vin_83, vexp_55 ; ecx 2647
T vroundsd_imm4, vin_84, vexp_65 ; ecx 2648
T vroundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 2649
T vroundsd_imm4, vin_85, vexp_59 ; ecx 2650
T vroundsd_imm4, vin_86, vexp_66 ; ecx 2651
T vroundsd_imm4, vexp_59, vexp_59 ; ecx 2652
T vroundsd_imm4, vin_87, vin_87 ; ecx 2653
T vroundsd_imm4, f64_41DFFFFFFFE00000, f64_41E0000000000000 ; ecx 2654
T vroundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 2655
T vroundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 2656
T vroundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 2657
T vroundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 2658
T vroundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 2659
T vroundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 2660
T vroundps_xmm_imm4, vin_88, vexp_75 ; ecx 2661
T vroundps_xmm_imm4, vin_89, vexp_76 ; ecx 2662
T vroundps_xmm_imm4, vin_90, vin_90 ; ecx 2663
T vroundps_xmm_imm4, vin_91, vin_91 ; ecx 2664
T vroundps_xmm_imm4, vin_92, vexp_77 ; ecx 2665
T vroundps_xmm_imm4, vin_93, vexp_78 ; ecx 2666
T vroundps_xmm_imm4, vin_94, vin_94 ; ecx 2667
T vroundps_xmm_imm4, vin_95, vin_95 ; ecx 2668
T vroundps_ymm_imm4, vin_112, vexp_112 ; ecx 2669
T vroundps_ymm_imm4, vin_113, vin_113 ; ecx 2670
T vroundps_ymm_imm4, vin_114, vexp_113 ; ecx 2671
T vroundps_ymm_imm4, vin_115, vin_115 ; ecx 2672
T vroundpd_xmm_imm4, vin_96, vexp_101 ; ecx 2673
T vroundpd_xmm_imm4, vin_97, vexp_102 ; ecx 2674
T vroundpd_xmm_imm4, vin_98, vexp_82 ; ecx 2675
T vroundpd_xmm_imm4, vin_99, vexp_103 ; ecx 2676
T vroundpd_xmm_imm4, vin_100, vexp_84 ; ecx 2677
T vroundpd_xmm_imm4, vin_101, vin_27 ; ecx 2678
T vroundpd_xmm_imm4, vin_102, vin_102 ; ecx 2679
T vroundpd_xmm_imm4, vin_20, vin_20 ; ecx 2680
T vroundpd_xmm_imm4, vin_103, vexp_85 ; ecx 2681
T vroundpd_xmm_imm4, vin_104, vexp_85 ; ecx 2682
T vroundpd_xmm_imm4, vin_105, vexp_104 ; ecx 2683
T vroundpd_xmm_imm4, vin_106, vexp_105 ; ecx 2684
T vroundpd_xmm_imm4, vin_107, vin_107 ; ecx 2685
T vroundpd_xmm_imm4, vin_108, vexp_89 ; ecx 2686
T vroundpd_xmm_imm4, vin_109, vexp_90 ; ecx 2687
T vroundpd_xmm_imm4, vin_110, vin_110 ; ecx 2688
T vroundpd_xmm_imm4, vin_111, vin_111 ; ecx 2689
T vroundpd_ymm_imm4, vin_116, vexp_130 ; ecx 2690
T vroundpd_ymm_imm4, vin_117, vexp_131 ; ecx 2691
T vroundpd_ymm_imm4, vin_118, vexp_118 ; ecx 2692
T vroundpd_ymm_imm4, vin_119, vin_119 ; ecx 2693
T vroundpd_ymm_imm4, vin_120, vexp_132 ; ecx 2694
T vroundpd_ymm_imm4, vin_121, vexp_133 ; ecx 2695
T vroundpd_ymm_imm4, vin_122, vexp_121 ; ecx 2696
T vroundpd_ymm_imm4, vin_123, vexp_122 ; ecx 2697
T vroundpd_ymm_imm4, vin_124, vin_124 ; ecx 2698
ldmxcsr [rel mxcsr_rz]
T cvtss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2699
T cvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2700
T cvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2701
T cvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 2702
T cvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 2703
T cvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 2704
T cvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2705
T cvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 2706
T cvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 2707
T cvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 2708
T cvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2709
T cvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2710
T cvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 2711
T cvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 2712
T cvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2713
T cvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2714
T cvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 2715
T cvtss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2716
T cvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2717
T cvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2718
T cvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 2719
T cvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2720
T cvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2721
T cvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2722
T cvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2723
T cvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2724
T cvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2725
T cvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2726
T cvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2727
T cvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2728
T cvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2729
T cvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2730
T cvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2731
T cvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2732
T cvtsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2733
T cvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2734
T cvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2735
T cvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2736
T cvtsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2737
T cvtsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2738
T cvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2739
T cvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2740
T cvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2741
T cvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2742
T cvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2743
T cvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2744
T cvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2745
T cvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2746
T cvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2747
T cvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2748
T cvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2749
T cvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2750
T cvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2751
T cvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2752
T cvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2753
T cvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2754
T cvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2755
T cvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2756
T cvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2757
T cvtsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 2758
T cvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2759
T cvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2760
T cvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2761
T cvtsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2762
T cvtsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2763
T cvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2764
T cvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2765
T cvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2766
T cvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2767
T cvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2768
T cvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2769
T cvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2770
T cvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2771
T cvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2772
T cvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2773
T cvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2774
T cvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2775
T cvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2776
T cvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2777
T cvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2778
T cvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2779
T cvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2780
T cvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2781
T cvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2782
T cvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2783
T cvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2784
T cvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2785
T cvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 2786
T cvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 2787
T cvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 2788
T cvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2789
T cvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 2790
T cvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 2791
T cvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 2792
T cvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2793
T cvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2794
T cvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 2795
T cvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 2796
T cvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2797
T cvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2798
T cvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 2799
T cvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2800
T cvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2801
T cvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2802
T cvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 2803
T cvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2804
T cvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2805
T cvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2806
T cvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2807
T cvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2808
T cvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2809
T cvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2810
T cvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2811
T cvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2812
T cvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2813
T cvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2814
T cvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2815
T cvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2816
T cvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2817
T cvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2818
T cvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2819
T cvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2820
T cvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2821
T cvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2822
T cvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2823
T cvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2824
T cvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2825
T cvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2826
T cvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2827
T cvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2828
T cvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2829
T cvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2830
T cvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2831
T cvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2832
T cvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2833
T cvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2834
T cvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2835
T cvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2836
T cvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2837
T cvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2838
T cvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2839
T cvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2840
T cvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2841
T cvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 2842
T cvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2843
T cvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2844
T cvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2845
T cvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2846
T cvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2847
T cvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2848
T cvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2849
T cvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2850
T cvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2851
T cvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2852
T cvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2853
T cvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2854
T cvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2855
T cvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2856
T cvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2857
T cvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2858
T cvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2859
T cvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2860
T cvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2861
T cvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2862
T cvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2863
T cvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2864
T cvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2865
T cvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2866
T vcvtss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2867
T vcvtss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2868
T vcvtss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2869
T vcvtss2si_r32, f32_4F000000, r32_80000000 ; ecx 2870
T vcvtss2si_r32, f32_CF000000, r32_80000000 ; ecx 2871
T vcvtss2si_r32, f32_CF000001, r32_80000000 ; ecx 2872
T vcvtss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2873
T vcvtss2si_r32, f32_5F000000, r32_80000000 ; ecx 2874
T vcvtss2si_r32, f32_DF000000, r32_80000000 ; ecx 2875
T vcvtss2si_r32, f32_DF000001, r32_80000000 ; ecx 2876
T vcvtss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2877
T vcvtss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2878
T vcvtss2si_r32, f32_7F800000, r32_80000000 ; ecx 2879
T vcvtss2si_r32, f32_FF800000, r32_80000000 ; ecx 2880
T vcvtss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2881
T vcvtss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2882
T vcvtss2si_r32, f32_7F800001, r32_80000000 ; ecx 2883
T vcvtss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2884
T vcvtss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2885
T vcvtss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2886
T vcvtss2si_r64, f32_4F000000, r32_80000000 ; ecx 2887
T vcvtss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2888
T vcvtss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2889
T vcvtss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2890
T vcvtss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2891
T vcvtss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2892
T vcvtss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2893
T vcvtss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2894
T vcvtss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2895
T vcvtss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2896
T vcvtss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2897
T vcvtss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2898
T vcvtss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2899
T vcvtss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2900
T vcvtsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2901
T vcvtsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2902
T vcvtsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2903
T vcvtsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2904
T vcvtsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2905
T vcvtsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2906
T vcvtsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2907
T vcvtsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2908
T vcvtsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2909
T vcvtsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2910
T vcvtsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2911
T vcvtsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2912
T vcvtsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2913
T vcvtsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2914
T vcvtsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2915
T vcvtsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 2916
T vcvtsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 2917
T vcvtsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 2918
T vcvtsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 2919
T vcvtsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 2920
T vcvtsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 2921
T vcvtsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 2922
T vcvtsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 2923
T vcvtsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 2924
T vcvtsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 2925
T vcvtsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 2926
T vcvtsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 2927
T vcvtsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2928
T vcvtsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2929
T vcvtsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2930
T vcvtsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2931
T vcvtsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2932
T vcvtsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 2933
T vcvtsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 2934
T vcvtsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 2935
T vcvtsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 2936
T vcvtsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 2937
T vcvtsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 2938
T vcvtsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 2939
T vcvtsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 2940
T vcvtsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 2941
T vcvtsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 2942
T vcvtsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 2943
T vcvtsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2944
T vcvtsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 2945
T vcvtsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 2946
T vcvtsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 2947
T vcvtsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 2948
T vcvtsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 2949
T vcvtsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 2950
T vcvttss2si_r32, f32_3FC00000, r32_00000001 ; ecx 2951
T vcvttss2si_r32, f32_C0200000, r32_FFFFFFFE ; ecx 2952
T vcvttss2si_r32, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2953
T vcvttss2si_r32, f32_4F000000, r32_80000000 ; ecx 2954
T vcvttss2si_r32, f32_CF000000, r32_80000000 ; ecx 2955
T vcvttss2si_r32, f32_CF000001, r32_80000000 ; ecx 2956
T vcvttss2si_r32, f32_5EFFFFFF, r32_80000000 ; ecx 2957
T vcvttss2si_r32, f32_5F000000, r32_80000000 ; ecx 2958
T vcvttss2si_r32, f32_DF000000, r32_80000000 ; ecx 2959
T vcvttss2si_r32, f32_DF000001, r32_80000000 ; ecx 2960
T vcvttss2si_r32, f32_7F7FFFFF, r32_80000000 ; ecx 2961
T vcvttss2si_r32, f32_FF7FFFFF, r32_80000000 ; ecx 2962
T vcvttss2si_r32, f32_7F800000, r32_80000000 ; ecx 2963
T vcvttss2si_r32, f32_FF800000, r32_80000000 ; ecx 2964
T vcvttss2si_r32, f32_7FC00000, r32_80000000 ; ecx 2965
T vcvttss2si_r32, f32_FFC00000, r32_80000000 ; ecx 2966
T vcvttss2si_r32, f32_7F800001, r32_80000000 ; ecx 2967
T vcvttss2si_r64, f32_3FC00000, r32_00000001 ; ecx 2968
T vcvttss2si_r64, f32_C0200000, r64_FFFFFFFFFFFFFFFE ; ecx 2969
T vcvttss2si_r64, f32_4EFFFFFF, r32_7FFFFF80 ; ecx 2970
T vcvttss2si_r64, f32_4F000000, r32_80000000 ; ecx 2971
T vcvttss2si_r64, f32_CF000000, r64_FFFFFFFF80000000 ; ecx 2972
T vcvttss2si_r64, f32_CF000001, r64_FFFFFFFF7FFFFF00 ; ecx 2973
T vcvttss2si_r64, f32_5EFFFFFF, r64_7FFFFF8000000000 ; ecx 2974
T vcvttss2si_r64, f32_5F000000, r64_8000000000000000 ; ecx 2975
T vcvttss2si_r64, f32_DF000000, r64_8000000000000000 ; ecx 2976
T vcvttss2si_r64, f32_DF000001, r64_8000000000000000 ; ecx 2977
T vcvttss2si_r64, f32_7F7FFFFF, r64_8000000000000000 ; ecx 2978
T vcvttss2si_r64, f32_FF7FFFFF, r64_8000000000000000 ; ecx 2979
T vcvttss2si_r64, f32_7F800000, r64_8000000000000000 ; ecx 2980
T vcvttss2si_r64, f32_FF800000, r64_8000000000000000 ; ecx 2981
T vcvttss2si_r64, f32_7FC00000, r64_8000000000000000 ; ecx 2982
T vcvttss2si_r64, f32_FFC00000, r64_8000000000000000 ; ecx 2983
T vcvttss2si_r64, f32_7F800001, r64_8000000000000000 ; ecx 2984
T vcvttsd2si_r32, f64_3FF8000000000000, r32_00000001 ; ecx 2985
T vcvttsd2si_r32, f64_C004000000000000, r32_FFFFFFFE ; ecx 2986
T vcvttsd2si_r32, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 2987
T vcvttsd2si_r32, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 2988
T vcvttsd2si_r32, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 2989
T vcvttsd2si_r32, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 2990
T vcvttsd2si_r32, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 2991
T vcvttsd2si_r32, f64_41E0000000000000, r32_80000000 ; ecx 2992
T vcvttsd2si_r32, f64_C1E0000000000000, r32_80000000 ; ecx 2993
T vcvttsd2si_r32, f64_C1E00000000CCCCD, r32_80000000 ; ecx 2994
T vcvttsd2si_r32, f64_C1E0000000100000, r32_80000000 ; ecx 2995
T vcvttsd2si_r32, f64_C1E0000000133333, r32_80000000 ; ecx 2996
T vcvttsd2si_r32, f64_C1E00000001FFFFF, r32_80000000 ; ecx 2997
T vcvttsd2si_r32, f64_C1E0000000200000, r32_80000000 ; ecx 2998
T vcvttsd2si_r32, f64_43DFFFFFFFFFFFFF, r32_80000000 ; ecx 2999
T vcvttsd2si_r32, f64_43E0000000000000, r32_80000000 ; ecx 3000
T vcvttsd2si_r32, f64_C3E0000000000000, r32_80000000 ; ecx 3001
T vcvttsd2si_r32, f64_C3E0000000000001, r32_80000000 ; ecx 3002
T vcvttsd2si_r32, f64_7FEFFFFFFFFFFFFF, r32_80000000 ; ecx 3003
T vcvttsd2si_r32, f64_FFEFFFFFFFFFFFFF, r32_80000000 ; ecx 3004
T vcvttsd2si_r32, f64_7FF0000000000000, r32_80000000 ; ecx 3005
T vcvttsd2si_r32, f64_FFF0000000000000, r32_80000000 ; ecx 3006
T vcvttsd2si_r32, f64_7FF8000000000000, r32_80000000 ; ecx 3007
T vcvttsd2si_r32, f64_FFF8000000000000, r32_80000000 ; ecx 3008
T vcvttsd2si_r32, f64_7FF0000000000001, r32_80000000 ; ecx 3009
T vcvttsd2si_r64, f64_3FF8000000000000, r32_00000001 ; ecx 3010
T vcvttsd2si_r64, f64_C004000000000000, r64_FFFFFFFFFFFFFFFE ; ecx 3011
T vcvttsd2si_r64, f64_41DFFFFFFFC00000, r32_7FFFFFFF ; ecx 3012
T vcvttsd2si_r64, f64_41DFFFFFFFD9999A, r32_7FFFFFFF ; ecx 3013
T vcvttsd2si_r64, f64_41DFFFFFFFE00000, r32_7FFFFFFF ; ecx 3014
T vcvttsd2si_r64, f64_41DFFFFFFFE66666, r32_7FFFFFFF ; ecx 3015
T vcvttsd2si_r64, f64_41DFFFFFFFFFFFFF, r32_7FFFFFFF ; ecx 3016
T vcvttsd2si_r64, f64_41E0000000000000, r32_80000000 ; ecx 3017
T vcvttsd2si_r64, f64_C1E0000000000000, r64_FFFFFFFF80000000 ; ecx 3018
T vcvttsd2si_r64, f64_C1E00000000CCCCD, r64_FFFFFFFF80000000 ; ecx 3019
T vcvttsd2si_r64, f64_C1E0000000100000, r64_FFFFFFFF80000000 ; ecx 3020
T vcvttsd2si_r64, f64_C1E0000000133333, r64_FFFFFFFF80000000 ; ecx 3021
T vcvttsd2si_r64, f64_C1E00000001FFFFF, r64_FFFFFFFF80000000 ; ecx 3022
T vcvttsd2si_r64, f64_C1E0000000200000, r64_FFFFFFFF7FFFFFFF ; ecx 3023
T vcvttsd2si_r64, f64_43DFFFFFFFFFFFFF, r64_7FFFFFFFFFFFFC00 ; ecx 3024
T vcvttsd2si_r64, f64_43E0000000000000, r64_8000000000000000 ; ecx 3025
T vcvttsd2si_r64, f64_C3E0000000000000, r64_8000000000000000 ; ecx 3026
T vcvttsd2si_r64, f64_C3E0000000000001, r64_8000000000000000 ; ecx 3027
T vcvttsd2si_r64, f64_7FEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 3028
T vcvttsd2si_r64, f64_FFEFFFFFFFFFFFFF, r64_8000000000000000 ; ecx 3029
T vcvttsd2si_r64, f64_7FF0000000000000, r64_8000000000000000 ; ecx 3030
T vcvttsd2si_r64, f64_FFF0000000000000, r64_8000000000000000 ; ecx 3031
T vcvttsd2si_r64, f64_7FF8000000000000, r64_8000000000000000 ; ecx 3032
T vcvttsd2si_r64, f64_FFF8000000000000, r64_8000000000000000 ; ecx 3033
T vcvttsd2si_r64, f64_7FF0000000000001, r64_8000000000000000 ; ecx 3034
T cvtps2dq, vin_0, vexp_5 ; ecx 3035
T cvtps2dq, vin_1, vexp_1 ; ecx 3036
T cvtps2dq, vin_2, vexp_1 ; ecx 3037
T cvtps2dq, vin_3, vexp_1 ; ecx 3038
T cvtps2dq, vin_4, vexp_2 ; ecx 3039
T cvtps2dq, vin_5, vexp_6 ; ecx 3040
T cvtps2dq, vin_6, vexp_1 ; ecx 3041
T cvtps2dq, vin_7, vexp_1 ; ecx 3042
T cvtps2dq, vin_8, vexp_1 ; ecx 3043
T cvtps2dq, vin_9, vexp_4 ; ecx 3044
T cvttps2dq, vin_0, vexp_5 ; ecx 3045
T cvttps2dq, vin_1, vexp_1 ; ecx 3046
T cvttps2dq, vin_2, vexp_1 ; ecx 3047
T cvttps2dq, vin_3, vexp_1 ; ecx 3048
T cvttps2dq, vin_4, vexp_2 ; ecx 3049
T cvttps2dq, vin_5, vexp_6 ; ecx 3050
T cvttps2dq, vin_6, vexp_1 ; ecx 3051
T cvttps2dq, vin_7, vexp_1 ; ecx 3052
T cvttps2dq, vin_8, vexp_1 ; ecx 3053
T cvttps2dq, vin_9, vexp_4 ; ecx 3054
T cvtpd2dq, vin_10, vexp_14 ; ecx 3055
T cvtpd2dq, vin_11, vexp_8 ; ecx 3056
T cvtpd2dq, vin_12, vexp_8 ; ecx 3057
T cvtpd2dq, vin_13, vexp_13 ; ecx 3058
T cvtpd2dq, vin_14, vexp_9 ; ecx 3059
T cvtpd2dq, vin_15, vexp_9 ; ecx 3060
T cvtpd2dq, vin_16, vexp_9 ; ecx 3061
T cvtpd2dq, vin_17, vexp_9 ; ecx 3062
T cvtpd2dq, vin_18, vexp_9 ; ecx 3063
T cvtpd2dq, vin_19, vexp_9 ; ecx 3064
T cvtpd2dq, vin_20, vexp_9 ; ecx 3065
T cvtpd2dq, vin_21, vexp_9 ; ecx 3066
T cvtpd2dq, vin_22, vexp_10 ; ecx 3067
T cvtpd2dq, vin_23, vexp_15 ; ecx 3068
T cvtpd2dq, vin_24, vexp_12 ; ecx 3069
T cvtpd2dq, vin_25, vexp_8 ; ecx 3070
T cvtpd2dq, vin_26, vexp_8 ; ecx 3071
T cvtpd2dq, vin_27, vexp_9 ; ecx 3072
T cvtpd2dq, vin_28, vexp_9 ; ecx 3073
T cvtpd2dq, vin_29, vexp_9 ; ecx 3074
T cvtpd2dq, vin_30, vexp_9 ; ecx 3075
T cvtpd2dq, vin_31, vexp_9 ; ecx 3076
T cvtpd2dq, vin_32, vexp_9 ; ecx 3077
T cvtpd2dq, vin_33, vexp_9 ; ecx 3078
T cvtpd2dq, vin_34, vexp_9 ; ecx 3079
T cvtpd2dq, vin_35, vexp_9 ; ecx 3080
T cvttpd2dq, vin_10, vexp_14 ; ecx 3081
T cvttpd2dq, vin_11, vexp_8 ; ecx 3082
T cvttpd2dq, vin_12, vexp_8 ; ecx 3083
T cvttpd2dq, vin_13, vexp_13 ; ecx 3084
T cvttpd2dq, vin_14, vexp_9 ; ecx 3085
T cvttpd2dq, vin_15, vexp_9 ; ecx 3086
T cvttpd2dq, vin_16, vexp_9 ; ecx 3087
T cvttpd2dq, vin_17, vexp_9 ; ecx 3088
T cvttpd2dq, vin_18, vexp_9 ; ecx 3089
T cvttpd2dq, vin_19, vexp_9 ; ecx 3090
T cvttpd2dq, vin_20, vexp_9 ; ecx 3091
T cvttpd2dq, vin_21, vexp_9 ; ecx 3092
T cvttpd2dq, vin_22, vexp_10 ; ecx 3093
T cvttpd2dq, vin_23, vexp_15 ; ecx 3094
T cvttpd2dq, vin_24, vexp_12 ; ecx 3095
T cvttpd2dq, vin_25, vexp_8 ; ecx 3096
T cvttpd2dq, vin_26, vexp_8 ; ecx 3097
T cvttpd2dq, vin_27, vexp_9 ; ecx 3098
T cvttpd2dq, vin_28, vexp_9 ; ecx 3099
T cvttpd2dq, vin_29, vexp_9 ; ecx 3100
T cvttpd2dq, vin_30, vexp_9 ; ecx 3101
T cvttpd2dq, vin_31, vexp_9 ; ecx 3102
T cvttpd2dq, vin_32, vexp_9 ; ecx 3103
T cvttpd2dq, vin_33, vexp_9 ; ecx 3104
T cvttpd2dq, vin_34, vexp_9 ; ecx 3105
T cvttpd2dq, vin_35, vexp_9 ; ecx 3106
T cvtps2pi, vin_36, vexp_22 ; ecx 3107
T cvtps2pi, vin_37, vexp_17 ; ecx 3108
T cvtps2pi, vin_38, vexp_18 ; ecx 3109
T cvtps2pi, vin_39, vexp_18 ; ecx 3110
T cvtps2pi, vin_40, vexp_18 ; ecx 3111
T cvtps2pi, vin_41, vexp_18 ; ecx 3112
T cvtps2pi, vin_42, vexp_18 ; ecx 3113
T cvtps2pi, vin_43, vexp_18 ; ecx 3114
T cvtps2pi, vin_44, vexp_19 ; ecx 3115
T cvtps2pi, vin_45, vexp_23 ; ecx 3116
T cvtps2pi, vin_46, vexp_21 ; ecx 3117
T cvtps2pi, vin_47, vexp_18 ; ecx 3118
T cvtps2pi, vin_48, vexp_18 ; ecx 3119
T cvtps2pi, vin_49, vexp_18 ; ecx 3120
T cvtps2pi, vin_50, vexp_18 ; ecx 3121
T cvtps2pi, vin_51, vexp_18 ; ecx 3122
T cvtps2pi, vin_52, vexp_18 ; ecx 3123
T cvtps2pi, vin_53, vexp_18 ; ecx 3124
T cvttps2pi, vin_36, vexp_22 ; ecx 3125
T cvttps2pi, vin_37, vexp_17 ; ecx 3126
T cvttps2pi, vin_38, vexp_18 ; ecx 3127
T cvttps2pi, vin_39, vexp_18 ; ecx 3128
T cvttps2pi, vin_40, vexp_18 ; ecx 3129
T cvttps2pi, vin_41, vexp_18 ; ecx 3130
T cvttps2pi, vin_42, vexp_18 ; ecx 3131
T cvttps2pi, vin_43, vexp_18 ; ecx 3132
T cvttps2pi, vin_44, vexp_19 ; ecx 3133
T cvttps2pi, vin_45, vexp_23 ; ecx 3134
T cvttps2pi, vin_46, vexp_21 ; ecx 3135
T cvttps2pi, vin_47, vexp_18 ; ecx 3136
T cvttps2pi, vin_48, vexp_18 ; ecx 3137
T cvttps2pi, vin_49, vexp_18 ; ecx 3138
T cvttps2pi, vin_50, vexp_18 ; ecx 3139
T cvttps2pi, vin_51, vexp_18 ; ecx 3140
T cvttps2pi, vin_52, vexp_18 ; ecx 3141
T cvttps2pi, vin_53, vexp_18 ; ecx 3142
T cvtpd2pi, vin_10, vexp_22 ; ecx 3143
T cvtpd2pi, vin_11, vexp_24 ; ecx 3144
T cvtpd2pi, vin_12, vexp_24 ; ecx 3145
T cvtpd2pi, vin_13, vexp_26 ; ecx 3146
T cvtpd2pi, vin_14, vexp_18 ; ecx 3147
T cvtpd2pi, vin_15, vexp_18 ; ecx 3148
T cvtpd2pi, vin_16, vexp_18 ; ecx 3149
T cvtpd2pi, vin_17, vexp_18 ; ecx 3150
T cvtpd2pi, vin_18, vexp_18 ; ecx 3151
T cvtpd2pi, vin_19, vexp_18 ; ecx 3152
T cvtpd2pi, vin_20, vexp_18 ; ecx 3153
T cvtpd2pi, vin_21, vexp_18 ; ecx 3154
T cvtpd2pi, vin_22, vexp_19 ; ecx 3155
T cvtpd2pi, vin_23, vexp_23 ; ecx 3156
T cvtpd2pi, vin_24, vexp_25 ; ecx 3157
T cvtpd2pi, vin_25, vexp_24 ; ecx 3158
T cvtpd2pi, vin_26, vexp_24 ; ecx 3159
T cvtpd2pi, vin_27, vexp_18 ; ecx 3160
T cvtpd2pi, vin_28, vexp_18 ; ecx 3161
T cvtpd2pi, vin_29, vexp_18 ; ecx 3162
T cvtpd2pi, vin_30, vexp_18 ; ecx 3163
T cvtpd2pi, vin_31, vexp_18 ; ecx 3164
T cvtpd2pi, vin_32, vexp_18 ; ecx 3165
T cvtpd2pi, vin_33, vexp_18 ; ecx 3166
T cvtpd2pi, vin_34, vexp_18 ; ecx 3167
T cvtpd2pi, vin_35, vexp_18 ; ecx 3168
T cvttpd2pi, vin_10, vexp_22 ; ecx 3169
T cvttpd2pi, vin_11, vexp_24 ; ecx 3170
T cvttpd2pi, vin_12, vexp_24 ; ecx 3171
T cvttpd2pi, vin_13, vexp_26 ; ecx 3172
T cvttpd2pi, vin_14, vexp_18 ; ecx 3173
T cvttpd2pi, vin_15, vexp_18 ; ecx 3174
T cvttpd2pi, vin_16, vexp_18 ; ecx 3175
T cvttpd2pi, vin_17, vexp_18 ; ecx 3176
T cvttpd2pi, vin_18, vexp_18 ; ecx 3177
T cvttpd2pi, vin_19, vexp_18 ; ecx 3178
T cvttpd2pi, vin_20, vexp_18 ; ecx 3179
T cvttpd2pi, vin_21, vexp_18 ; ecx 3180
T cvttpd2pi, vin_22, vexp_19 ; ecx 3181
T cvttpd2pi, vin_23, vexp_23 ; ecx 3182
T cvttpd2pi, vin_24, vexp_25 ; ecx 3183
T cvttpd2pi, vin_25, vexp_24 ; ecx 3184
T cvttpd2pi, vin_26, vexp_24 ; ecx 3185
T cvttpd2pi, vin_27, vexp_18 ; ecx 3186
T cvttpd2pi, vin_28, vexp_18 ; ecx 3187
T cvttpd2pi, vin_29, vexp_18 ; ecx 3188
T cvttpd2pi, vin_30, vexp_18 ; ecx 3189
T cvttpd2pi, vin_31, vexp_18 ; ecx 3190
T cvttpd2pi, vin_32, vexp_18 ; ecx 3191
T cvttpd2pi, vin_33, vexp_18 ; ecx 3192
T cvttpd2pi, vin_34, vexp_18 ; ecx 3193
T cvttpd2pi, vin_35, vexp_18 ; ecx 3194
T vcvtps2dq_xmm, vin_0, vexp_5 ; ecx 3195
T vcvtps2dq_xmm, vin_1, vexp_1 ; ecx 3196
T vcvtps2dq_xmm, vin_2, vexp_1 ; ecx 3197
T vcvtps2dq_xmm, vin_3, vexp_1 ; ecx 3198
T vcvtps2dq_xmm, vin_4, vexp_2 ; ecx 3199
T vcvtps2dq_xmm, vin_5, vexp_6 ; ecx 3200
T vcvtps2dq_xmm, vin_6, vexp_1 ; ecx 3201
T vcvtps2dq_xmm, vin_7, vexp_1 ; ecx 3202
T vcvtps2dq_xmm, vin_8, vexp_1 ; ecx 3203
T vcvtps2dq_xmm, vin_9, vexp_4 ; ecx 3204
T vcvtps2dq_ymm, vin_54, vexp_32 ; ecx 3205
T vcvtps2dq_ymm, vin_55, vexp_28 ; ecx 3206
T vcvtps2dq_ymm, vin_56, vexp_29 ; ecx 3207
T vcvtps2dq_ymm, vin_57, vexp_33 ; ecx 3208
T vcvtps2dq_ymm, vin_58, vexp_28 ; ecx 3209
T vcvtps2dq_ymm, vin_59, vexp_31 ; ecx 3210
T vcvttps2dq_xmm, vin_0, vexp_5 ; ecx 3211
T vcvttps2dq_xmm, vin_1, vexp_1 ; ecx 3212
T vcvttps2dq_xmm, vin_2, vexp_1 ; ecx 3213
T vcvttps2dq_xmm, vin_3, vexp_1 ; ecx 3214
T vcvttps2dq_xmm, vin_4, vexp_2 ; ecx 3215
T vcvttps2dq_xmm, vin_5, vexp_6 ; ecx 3216
T vcvttps2dq_xmm, vin_6, vexp_1 ; ecx 3217
T vcvttps2dq_xmm, vin_7, vexp_1 ; ecx 3218
T vcvttps2dq_xmm, vin_8, vexp_1 ; ecx 3219
T vcvttps2dq_xmm, vin_9, vexp_4 ; ecx 3220
T vcvttps2dq_ymm, vin_54, vexp_32 ; ecx 3221
T vcvttps2dq_ymm, vin_55, vexp_28 ; ecx 3222
T vcvttps2dq_ymm, vin_56, vexp_29 ; ecx 3223
T vcvttps2dq_ymm, vin_57, vexp_33 ; ecx 3224
T vcvttps2dq_ymm, vin_58, vexp_28 ; ecx 3225
T vcvttps2dq_ymm, vin_59, vexp_31 ; ecx 3226
T vcvtpd2dq_xmm, vin_10, vexp_14 ; ecx 3227
T vcvtpd2dq_xmm, vin_11, vexp_8 ; ecx 3228
T vcvtpd2dq_xmm, vin_12, vexp_8 ; ecx 3229
T vcvtpd2dq_xmm, vin_13, vexp_13 ; ecx 3230
T vcvtpd2dq_xmm, vin_14, vexp_9 ; ecx 3231
T vcvtpd2dq_xmm, vin_15, vexp_9 ; ecx 3232
T vcvtpd2dq_xmm, vin_16, vexp_9 ; ecx 3233
T vcvtpd2dq_xmm, vin_17, vexp_9 ; ecx 3234
T vcvtpd2dq_xmm, vin_18, vexp_9 ; ecx 3235
T vcvtpd2dq_xmm, vin_19, vexp_9 ; ecx 3236
T vcvtpd2dq_xmm, vin_20, vexp_9 ; ecx 3237
T vcvtpd2dq_xmm, vin_21, vexp_9 ; ecx 3238
T vcvtpd2dq_xmm, vin_22, vexp_10 ; ecx 3239
T vcvtpd2dq_xmm, vin_23, vexp_15 ; ecx 3240
T vcvtpd2dq_xmm, vin_24, vexp_12 ; ecx 3241
T vcvtpd2dq_xmm, vin_25, vexp_8 ; ecx 3242
T vcvtpd2dq_xmm, vin_26, vexp_8 ; ecx 3243
T vcvtpd2dq_xmm, vin_27, vexp_9 ; ecx 3244
T vcvtpd2dq_xmm, vin_28, vexp_9 ; ecx 3245
T vcvtpd2dq_xmm, vin_29, vexp_9 ; ecx 3246
T vcvtpd2dq_xmm, vin_30, vexp_9 ; ecx 3247
T vcvtpd2dq_xmm, vin_31, vexp_9 ; ecx 3248
T vcvtpd2dq_xmm, vin_32, vexp_9 ; ecx 3249
T vcvtpd2dq_xmm, vin_33, vexp_9 ; ecx 3250
T vcvtpd2dq_xmm, vin_34, vexp_9 ; ecx 3251
T vcvtpd2dq_xmm, vin_35, vexp_9 ; ecx 3252
T vcvtpd2dq_ymm, vin_60, vexp_39 ; ecx 3253
T vcvtpd2dq_ymm, vin_61, vexp_40 ; ecx 3254
T vcvtpd2dq_ymm, vin_62, vexp_1 ; ecx 3255
T vcvtpd2dq_ymm, vin_63, vexp_1 ; ecx 3256
T vcvtpd2dq_ymm, vin_64, vexp_1 ; ecx 3257
T vcvtpd2dq_ymm, vin_65, vexp_1 ; ecx 3258
T vcvtpd2dq_ymm, vin_66, vexp_35 ; ecx 3259
T vcvtpd2dq_ymm, vin_67, vexp_41 ; ecx 3260
T vcvtpd2dq_ymm, vin_68, vexp_42 ; ecx 3261
T vcvtpd2dq_ymm, vin_69, vexp_1 ; ecx 3262
T vcvtpd2dq_ymm, vin_70, vexp_1 ; ecx 3263
T vcvtpd2dq_ymm, vin_71, vexp_1 ; ecx 3264
T vcvtpd2dq_ymm, vin_72, vexp_1 ; ecx 3265
T vcvtpd2dq_ymm, vin_73, vexp_38 ; ecx 3266
T vcvttpd2dq_xmm, vin_10, vexp_14 ; ecx 3267
T vcvttpd2dq_xmm, vin_11, vexp_8 ; ecx 3268
T vcvttpd2dq_xmm, vin_12, vexp_8 ; ecx 3269
T vcvttpd2dq_xmm, vin_13, vexp_13 ; ecx 3270
T vcvttpd2dq_xmm, vin_14, vexp_9 ; ecx 3271
T vcvttpd2dq_xmm, vin_15, vexp_9 ; ecx 3272
T vcvttpd2dq_xmm, vin_16, vexp_9 ; ecx 3273
T vcvttpd2dq_xmm, vin_17, vexp_9 ; ecx 3274
T vcvttpd2dq_xmm, vin_18, vexp_9 ; ecx 3275
T vcvttpd2dq_xmm, vin_19, vexp_9 ; ecx 3276
T vcvttpd2dq_xmm, vin_20, vexp_9 ; ecx 3277
T vcvttpd2dq_xmm, vin_21, vexp_9 ; ecx 3278
T vcvttpd2dq_xmm, vin_22, vexp_10 ; ecx 3279
T vcvttpd2dq_xmm, vin_23, vexp_15 ; ecx 3280
T vcvttpd2dq_xmm, vin_24, vexp_12 ; ecx 3281
T vcvttpd2dq_xmm, vin_25, vexp_8 ; ecx 3282
T vcvttpd2dq_xmm, vin_26, vexp_8 ; ecx 3283
T vcvttpd2dq_xmm, vin_27, vexp_9 ; ecx 3284
T vcvttpd2dq_xmm, vin_28, vexp_9 ; ecx 3285
T vcvttpd2dq_xmm, vin_29, vexp_9 ; ecx 3286
T vcvttpd2dq_xmm, vin_30, vexp_9 ; ecx 3287
T vcvttpd2dq_xmm, vin_31, vexp_9 ; ecx 3288
T vcvttpd2dq_xmm, vin_32, vexp_9 ; ecx 3289
T vcvttpd2dq_xmm, vin_33, vexp_9 ; ecx 3290
T vcvttpd2dq_xmm, vin_34, vexp_9 ; ecx 3291
T vcvttpd2dq_xmm, vin_35, vexp_9 ; ecx 3292
T vcvttpd2dq_ymm, vin_60, vexp_39 ; ecx 3293
T vcvttpd2dq_ymm, vin_61, vexp_40 ; ecx 3294
T vcvttpd2dq_ymm, vin_62, vexp_1 ; ecx 3295
T vcvttpd2dq_ymm, vin_63, vexp_1 ; ecx 3296
T vcvttpd2dq_ymm, vin_64, vexp_1 ; ecx 3297
T vcvttpd2dq_ymm, vin_65, vexp_1 ; ecx 3298
T vcvttpd2dq_ymm, vin_66, vexp_35 ; ecx 3299
T vcvttpd2dq_ymm, vin_67, vexp_41 ; ecx 3300
T vcvttpd2dq_ymm, vin_68, vexp_42 ; ecx 3301
T vcvttpd2dq_ymm, vin_69, vexp_1 ; ecx 3302
T vcvttpd2dq_ymm, vin_70, vexp_1 ; ecx 3303
T vcvttpd2dq_ymm, vin_71, vexp_1 ; ecx 3304
T vcvttpd2dq_ymm, vin_72, vexp_1 ; ecx 3305
T vcvttpd2dq_ymm, vin_73, vexp_38 ; ecx 3306
T roundss_imm4, vin_74, vexp_43 ; ecx 3307
T roundss_imm4, vin_75, vexp_44 ; ecx 3308
T roundss_imm4, vin_76, vexp_43 ; ecx 3309
T roundss_imm4, vin_77, vexp_45 ; ecx 3310
T roundss_imm4, f32_C0200000, vexp_46 ; ecx 3311
T roundss_imm4, vin_78, vexp_51 ; ecx 3312
T roundss_imm4, vin_79, vexp_54 ; ecx 3313
T roundss_imm4, vexp_47, vexp_47 ; ecx 3314
T roundss_imm4, vin_80, vin_80 ; ecx 3315
T roundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 3316
T roundss_imm4, f32_4F000000, f32_4F000000 ; ecx 3317
T roundss_imm4, f32_5F000000, f32_5F000000 ; ecx 3318
T roundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 3319
T roundss_imm4, f32_7F800000, f32_7F800000 ; ecx 3320
T roundss_imm4, f32_FF800000, f32_FF800000 ; ecx 3321
T roundsd_imm4, vin_81, vexp_55 ; ecx 3322
T roundsd_imm4, vin_82, vexp_56 ; ecx 3323
T roundsd_imm4, vin_83, vexp_55 ; ecx 3324
T roundsd_imm4, vin_84, vexp_57 ; ecx 3325
T roundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 3326
T roundsd_imm4, vin_85, vexp_63 ; ecx 3327
T roundsd_imm4, vin_86, vexp_66 ; ecx 3328
T roundsd_imm4, vexp_59, vexp_59 ; ecx 3329
T roundsd_imm4, vin_87, vin_87 ; ecx 3330
T roundsd_imm4, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 3331
T roundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 3332
T roundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 3333
T roundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 3334
T roundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 3335
T roundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 3336
T roundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 3337
T roundps_imm4, vin_88, vexp_67 ; ecx 3338
T roundps_imm4, vin_89, vexp_79 ; ecx 3339
T roundps_imm4, vin_90, vin_90 ; ecx 3340
T roundps_imm4, vin_91, vin_91 ; ecx 3341
T roundps_imm4, vin_92, vexp_69 ; ecx 3342
T roundps_imm4, vin_93, vexp_80 ; ecx 3343
T roundps_imm4, vin_94, vin_94 ; ecx 3344
T roundps_imm4, vin_95, vin_95 ; ecx 3345
T roundpd_imm4, vin_96, vexp_55 ; ecx 3346
T roundpd_imm4, vin_97, vexp_81 ; ecx 3347
T roundpd_imm4, vin_98, vexp_106 ; ecx 3348
T roundpd_imm4, vin_99, vexp_103 ; ecx 3349
T roundpd_imm4, vin_100, vexp_93 ; ecx 3350
T roundpd_imm4, vin_101, vin_27 ; ecx 3351
T roundpd_imm4, vin_102, vin_102 ; ecx 3352
T roundpd_imm4, vin_20, vin_20 ; ecx 3353
T roundpd_imm4, vin_103, vexp_85 ; ecx 3354
T roundpd_imm4, vin_104, vexp_86 ; ecx 3355
T roundpd_imm4, vin_105, vexp_87 ; ecx 3356
T roundpd_imm4, vin_106, vexp_107 ; ecx 3357
T roundpd_imm4, vin_107, vin_107 ; ecx 3358
T roundpd_imm4, vin_108, vexp_99 ; ecx 3359
T roundpd_imm4, vin_109, vexp_90 ; ecx 3360
T roundpd_imm4, vin_110, vin_110 ; ecx 3361
T roundpd_imm4, vin_111, vin_111 ; ecx 3362
T vroundss_imm4, vin_74, vexp_43 ; ecx 3363
T vroundss_imm4, vin_75, vexp_44 ; ecx 3364
T vroundss_imm4, vin_76, vexp_43 ; ecx 3365
T vroundss_imm4, vin_77, vexp_45 ; ecx 3366
T vroundss_imm4, f32_C0200000, vexp_46 ; ecx 3367
T vroundss_imm4, vin_78, vexp_51 ; ecx 3368
T vroundss_imm4, vin_79, vexp_54 ; ecx 3369
T vroundss_imm4, vexp_47, vexp_47 ; ecx 3370
T vroundss_imm4, vin_80, vin_80 ; ecx 3371
T vroundss_imm4, f32_4EFFFFFF, f32_4EFFFFFF ; ecx 3372
T vroundss_imm4, f32_4F000000, f32_4F000000 ; ecx 3373
T vroundss_imm4, f32_5F000000, f32_5F000000 ; ecx 3374
T vroundss_imm4, f32_7F7FFFFF, f32_7F7FFFFF ; ecx 3375
T vroundss_imm4, f32_7F800000, f32_7F800000 ; ecx 3376
T vroundss_imm4, f32_FF800000, f32_FF800000 ; ecx 3377
T vroundsd_imm4, vin_81, vexp_55 ; ecx 3378
T vroundsd_imm4, vin_82, vexp_56 ; ecx 3379
T vroundsd_imm4, vin_83, vexp_55 ; ecx 3380
T vroundsd_imm4, vin_84, vexp_57 ; ecx 3381
T vroundsd_imm4, f64_C004000000000000, vexp_58 ; ecx 3382
T vroundsd_imm4, vin_85, vexp_63 ; ecx 3383
T vroundsd_imm4, vin_86, vexp_66 ; ecx 3384
T vroundsd_imm4, vexp_59, vexp_59 ; ecx 3385
T vroundsd_imm4, vin_87, vin_87 ; ecx 3386
T vroundsd_imm4, f64_41DFFFFFFFE00000, f64_41DFFFFFFFC00000 ; ecx 3387
T vroundsd_imm4, f64_41E0000000000000, f64_41E0000000000000 ; ecx 3388
T vroundsd_imm4, f64_C1E0000000100000, f64_C1E0000000000000 ; ecx 3389
T vroundsd_imm4, f64_43E0000000000000, f64_43E0000000000000 ; ecx 3390
T vroundsd_imm4, f64_7FEFFFFFFFFFFFFF, f64_7FEFFFFFFFFFFFFF ; ecx 3391
T vroundsd_imm4, f64_7FF0000000000000, f64_7FF0000000000000 ; ecx 3392
T vroundsd_imm4, f64_FFF0000000000000, f64_FFF0000000000000 ; ecx 3393
T vroundps_xmm_imm4, vin_88, vexp_67 ; ecx 3394
T vroundps_xmm_imm4, vin_89, vexp_79 ; ecx 3395
T vroundps_xmm_imm4, vin_90, vin_90 ; ecx 3396
T vroundps_xmm_imm4, vin_91, vin_91 ; ecx 3397
T vroundps_xmm_imm4, vin_92, vexp_69 ; ecx 3398
T vroundps_xmm_imm4, vin_93, vexp_80 ; ecx 3399
T vroundps_xmm_imm4, vin_94, vin_94 ; ecx 3400
T vroundps_xmm_imm4, vin_95, vin_95 ; ecx 3401
T vroundps_ymm_imm4, vin_112, vexp_114 ; ecx 3402
T vroundps_ymm_imm4, vin_113, vin_113 ; ecx 3403
T vroundps_ymm_imm4, vin_114, vexp_115 ; ecx 3404
T vroundps_ymm_imm4, vin_115, vin_115 ; ecx 3405
T vroundpd_xmm_imm4, vin_96, vexp_55 ; ecx 3406
T vroundpd_xmm_imm4, vin_97, vexp_81 ; ecx 3407
T vroundpd_xmm_imm4, vin_98, vexp_106 ; ecx 3408
T vroundpd_xmm_imm4, vin_99, vexp_103 ; ecx 3409
T vroundpd_xmm_imm4, vin_100, vexp_93 ; ecx 3410
T vroundpd_xmm_imm4, vin_101, vin_27 ; ecx 3411
T vroundpd_xmm_imm4, vin_102, vin_102 ; ecx 3412
T vroundpd_xmm_imm4, vin_20, vin_20 ; ecx 3413
T vroundpd_xmm_imm4, vin_103, vexp_85 ; ecx 3414
T vroundpd_xmm_imm4, vin_104, vexp_86 ; ecx 3415
T vroundpd_xmm_imm4, vin_105, vexp_87 ; ecx 3416
T vroundpd_xmm_imm4, vin_106, vexp_107 ; ecx 3417
T vroundpd_xmm_imm4, vin_107, vin_107 ; ecx 3418
T vroundpd_xmm_imm4, vin_108, vexp_99 ; ecx 3419
T vroundpd_xmm_imm4, vin_109, vexp_90 ; ecx 3420
T vroundpd_xmm_imm4, vin_110, vin_110 ; ecx 3421
T vroundpd_xmm_imm4, vin_111, vin_111 ; ecx 3422
T vroundpd_ymm_imm4, vin_116, vexp_116 ; ecx 3423
T vroundpd_ymm_imm4, vin_117, vexp_134 ; ecx 3424
T vroundpd_ymm_imm4, vin_118, vexp_135 ; ecx 3425
T vroundpd_ymm_imm4, vin_119, vin_119 ; ecx 3426
T vroundpd_ymm_imm4, vin_120, vexp_119 ; ecx 3427
T vroundpd_ymm_imm4, vin_121, vexp_136 ; ecx 3428
T vroundpd_ymm_imm4, vin_122, vexp_128 ; ecx 3429
T vroundpd_ymm_imm4, vin_123, vexp_122 ; ecx 3430
T vroundpd_ymm_imm4, vin_124, vin_124 ; ecx 3431

fail:
hlt

cvtss2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvtss2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvtss2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvtss2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvtsd2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvtsd2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvtsd2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvtsd2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvttss2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvttss2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvttss2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvttss2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvttsd2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvttsd2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvttsd2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
cvttsd2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvtss2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvtss2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvtss2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvtss2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvtsd2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvtsd2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvtsd2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvtsd2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvttss2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvttss2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvttss2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movss xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvttss2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvttsd2si_r32:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvttsd2si eax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

vcvttsd2si_r64:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movsd xmm0, [rdx + rax]
mov r8, [rdx + rsi]
mov rax, rbx
vcvttsd2si rax, xmm0
cmp rax, r8
jne fail
inc ecx
ret

cvtps2dq:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvtps2dq xmm1, xmm0
movups xmm2, [rdx + rsi]
pxor xmm1, xmm2
ptest xmm1, xmm1
jnz fail
inc ecx
ret

cvttps2dq:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvttps2dq xmm1, xmm0
movups xmm2, [rdx + rsi]
pxor xmm1, xmm2
ptest xmm1, xmm1
jnz fail
inc ecx
ret

cvtpd2dq:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvtpd2dq xmm1, xmm0
movups xmm2, [rdx + rsi]
pxor xmm1, xmm2
ptest xmm1, xmm1
jnz fail
inc ecx
ret

cvttpd2dq:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvttpd2dq xmm1, xmm0
movups xmm2, [rdx + rsi]
pxor xmm1, xmm2
ptest xmm1, xmm1
jnz fail
inc ecx
ret

cvtps2pi:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movq xmm0, [rdx + rax]
cvtps2pi mm1, xmm0
movq rax, mm1
emms
cmp rax, [rdx + rsi]
jne fail
inc ecx
ret

cvttps2pi:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movq xmm0, [rdx + rax]
cvttps2pi mm1, xmm0
movq rax, mm1
emms
cmp rax, [rdx + rsi]
jne fail
inc ecx
ret

cvtpd2pi:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvtpd2pi mm1, xmm0
movq rax, mm1
emms
cmp rax, [rdx + rsi]
jne fail
inc ecx
ret

cvttpd2pi:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
cvttpd2pi mm1, xmm0
movq rax, mm1
emms
cmp rax, [rdx + rsi]
jne fail
inc ecx
ret

vcvtps2dq_xmm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vcvtps2dq xmm1, xmm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vcvtps2dq_ymm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vcvtps2dq ymm1, ymm0
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vcvttps2dq_xmm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vcvttps2dq xmm1, xmm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vcvttps2dq_ymm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vcvttps2dq ymm1, ymm0
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vcvtpd2dq_xmm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vcvtpd2dq xmm1, xmm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vcvtpd2dq_ymm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vcvtpd2dq xmm1, ymm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vcvttpd2dq_xmm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vcvttpd2dq xmm1, xmm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vcvttpd2dq_ymm:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vcvttpd2dq xmm1, ymm0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

roundss_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundss xmm0, xmm0, 0
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundss_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundss xmm0, xmm0, 1
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundss_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundss xmm0, xmm0, 2
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundss_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundss xmm0, xmm0, 3
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundss_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundss xmm0, xmm0, 4
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundsd_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundsd xmm0, xmm0, 0
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundsd_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundsd xmm0, xmm0, 1
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundsd_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundsd xmm0, xmm0, 2
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundsd_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundsd xmm0, xmm0, 3
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundsd_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundsd xmm0, xmm0, 4
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundps_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundps xmm0, xmm0, 0
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundps_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundps xmm0, xmm0, 1
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundps_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundps xmm0, xmm0, 2
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundps_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundps xmm0, xmm0, 3
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundps_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundps xmm0, xmm0, 4
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundpd_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundpd xmm0, xmm0, 0
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundpd_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundpd xmm0, xmm0, 1
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundpd_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundpd xmm0, xmm0, 2
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundpd_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundpd xmm0, xmm0, 3
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

roundpd_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
movups xmm0, [rdx + rax]
roundpd xmm0, xmm0, 4
movups xmm2, [rdx + rsi]
pxor xmm0, xmm2
ptest xmm0, xmm0
jnz fail
inc ecx
ret

vroundss_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundss xmm1, xmm0, xmm0, 0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundss_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundss xmm1, xmm0, xmm0, 1
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundss_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundss xmm1, xmm0, xmm0, 2
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundss_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundss xmm1, xmm0, xmm0, 3
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundss_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundss xmm1, xmm0, xmm0, 4
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundsd_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundsd xmm1, xmm0, xmm0, 0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundsd_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundsd xmm1, xmm0, xmm0, 1
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundsd_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundsd xmm1, xmm0, xmm0, 2
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundsd_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundsd xmm1, xmm0, xmm0, 3
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundsd_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundsd xmm1, xmm0, xmm0, 4
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_xmm_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundps xmm1, xmm0, 0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_xmm_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundps xmm1, xmm0, 1
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_xmm_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundps xmm1, xmm0, 2
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_xmm_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundps xmm1, xmm0, 3
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_xmm_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundps xmm1, xmm0, 4
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundps_ymm_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundps ymm1, ymm0, 0
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundps_ymm_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundps ymm1, ymm0, 1
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundps_ymm_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundps ymm1, ymm0, 2
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundps_ymm_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundps ymm1, ymm0, 3
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundps_ymm_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundps ymm1, ymm0, 4
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundpd_xmm_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundpd xmm1, xmm0, 0
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundpd_xmm_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundpd xmm1, xmm0, 1
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundpd_xmm_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundpd xmm1, xmm0, 2
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundpd_xmm_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundpd xmm1, xmm0, 3
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundpd_xmm_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups xmm0, [rdx + rax]
vroundpd xmm1, xmm0, 4
vmovups xmm2, [rdx + rsi]
vpxor xmm1, xmm1, xmm2
vptest xmm1, xmm1
jnz fail
inc ecx
ret

vroundpd_ymm_imm0:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundpd ymm1, ymm0, 0
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundpd_ymm_imm1:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundpd ymm1, ymm0, 1
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundpd_ymm_imm2:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundpd ymm1, ymm0, 2
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundpd_ymm_imm3:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundpd ymm1, ymm0, 3
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

vroundpd_ymm_imm4:
movzx eax, si
shr esi, 16
lea rdx, [rel $$]
vmovups ymm0, [rdx + rax]
vroundpd ymm1, ymm0, 4
vmovups ymm2, [rdx + rsi]
vxorps ymm1, ymm1, ymm2
vptest ymm1, ymm1
jnz fail
inc ecx
ret

align 32
mxcsr_rne: dd 0x00001F80 ; round to nearest even, all exceptions masked
mxcsr_rd: dd 0x00003F80 ; round down, all exceptions masked
mxcsr_ru: dd 0x00005F80 ; round up, all exceptions masked
mxcsr_rz: dd 0x00007F80 ; round toward zero, all exceptions masked
f32_3FC00000: dd 0x3FC00000, 0x00000000, 0x00000000, 0x00000000 ; 1.5
r32_00000002: dq 0x0000000000000002 ; 2, upper 32 bits zero
f32_C0200000: dd 0xC0200000, 0x00000000, 0x00000000, 0x00000000 ; -2.5
r32_FFFFFFFE: dq 0x00000000FFFFFFFE ; -2, upper 32 bits zero
f32_4EFFFFFF: dd 0x4EFFFFFF, 0x00000000, 0x00000000, 0x00000000 ; 2147483520
r32_7FFFFF80: dq 0x000000007FFFFF80 ; 2147483520, upper 32 bits zero
f32_4F000000: dd 0x4F000000, 0x00000000, 0x00000000, 0x00000000 ; 2^31
r32_80000000: dq 0x0000000080000000 ; indefinite or -2147483648, upper 32 bits zero
f32_CF000000: dd 0xCF000000, 0x00000000, 0x00000000, 0x00000000 ; -2^31
f32_CF000001: dd 0xCF000001, 0x00000000, 0x00000000, 0x00000000 ; -2147483904
f32_5EFFFFFF: dd 0x5EFFFFFF, 0x00000000, 0x00000000, 0x00000000 ; 9223371487098961920
f32_5F000000: dd 0x5F000000, 0x00000000, 0x00000000, 0x00000000 ; 2^63
f32_DF000000: dd 0xDF000000, 0x00000000, 0x00000000, 0x00000000 ; -2^63
f32_DF000001: dd 0xDF000001, 0x00000000, 0x00000000, 0x00000000 ; -9223373136366403584
f32_7F7FFFFF: dd 0x7F7FFFFF, 0x00000000, 0x00000000, 0x00000000 ; +FLT_MAX
f32_FF7FFFFF: dd 0xFF7FFFFF, 0x00000000, 0x00000000, 0x00000000 ; -FLT_MAX
f32_7F800000: dd 0x7F800000, 0x00000000, 0x00000000, 0x00000000 ; +inf
f32_FF800000: dd 0xFF800000, 0x00000000, 0x00000000, 0x00000000 ; -inf
f32_7FC00000: dd 0x7FC00000, 0x00000000, 0x00000000, 0x00000000 ; +qNaN
f32_FFC00000: dd 0xFFC00000, 0x00000000, 0x00000000, 0x00000000 ; -qNaN
f32_7F800001: dd 0x7F800001, 0x00000000, 0x00000000, 0x00000000 ; +sNaN
r64_FFFFFFFFFFFFFFFE: dq 0xFFFFFFFFFFFFFFFE ; -2
r64_FFFFFFFF80000000: dq 0xFFFFFFFF80000000 ; -2147483648
r64_FFFFFFFF7FFFFF00: dq 0xFFFFFFFF7FFFFF00 ; -2147483904
r64_7FFFFF8000000000: dq 0x7FFFFF8000000000 ; 9223371487098961920
r64_8000000000000000: dq 0x8000000000000000 ; indefinite or -9223372036854775808
f64_3FF8000000000000: dq 0x3FF8000000000000, 0x0000000000000000 ; 1.5
f64_C004000000000000: dq 0xC004000000000000, 0x0000000000000000 ; -2.5
f64_41DFFFFFFFC00000: dq 0x41DFFFFFFFC00000, 0x0000000000000000 ; 2147483647
r32_7FFFFFFF: dq 0x000000007FFFFFFF ; 2147483647, upper 32 bits zero
f64_41DFFFFFFFD9999A: dq 0x41DFFFFFFFD9999A, 0x0000000000000000 ; 2147483647.4
f64_41DFFFFFFFE00000: dq 0x41DFFFFFFFE00000, 0x0000000000000000 ; 2147483647.5
f64_41DFFFFFFFE66666: dq 0x41DFFFFFFFE66666, 0x0000000000000000 ; 2147483647.6
f64_41DFFFFFFFFFFFFF: dq 0x41DFFFFFFFFFFFFF, 0x0000000000000000 ; 2147483647.9999998
f64_41E0000000000000: dq 0x41E0000000000000, 0x0000000000000000 ; 2^31
f64_C1E0000000000000: dq 0xC1E0000000000000, 0x0000000000000000 ; -2^31
f64_C1E00000000CCCCD: dq 0xC1E00000000CCCCD, 0x0000000000000000 ; -2147483648.4
f64_C1E0000000100000: dq 0xC1E0000000100000, 0x0000000000000000 ; -2147483648.5
f64_C1E0000000133333: dq 0xC1E0000000133333, 0x0000000000000000 ; -2147483648.6
f64_C1E00000001FFFFF: dq 0xC1E00000001FFFFF, 0x0000000000000000 ; -2147483648.9999995
f64_C1E0000000200000: dq 0xC1E0000000200000, 0x0000000000000000 ; -2147483649
f64_43DFFFFFFFFFFFFF: dq 0x43DFFFFFFFFFFFFF, 0x0000000000000000 ; 9223372036854774784
f64_43E0000000000000: dq 0x43E0000000000000, 0x0000000000000000 ; 2^63
f64_C3E0000000000000: dq 0xC3E0000000000000, 0x0000000000000000 ; -2^63
f64_C3E0000000000001: dq 0xC3E0000000000001, 0x0000000000000000 ; -9223372036854777856
f64_7FEFFFFFFFFFFFFF: dq 0x7FEFFFFFFFFFFFFF, 0x0000000000000000 ; +DBL_MAX
f64_FFEFFFFFFFFFFFFF: dq 0xFFEFFFFFFFFFFFFF, 0x0000000000000000 ; -DBL_MAX
f64_7FF0000000000000: dq 0x7FF0000000000000, 0x0000000000000000 ; +inf
f64_FFF0000000000000: dq 0xFFF0000000000000, 0x0000000000000000 ; -inf
f64_7FF8000000000000: dq 0x7FF8000000000000, 0x0000000000000000 ; +qNaN
f64_FFF8000000000000: dq 0xFFF8000000000000, 0x0000000000000000 ; -qNaN
f64_7FF0000000000001: dq 0x7FF0000000000001, 0x0000000000000000 ; +sNaN
r64_FFFFFFFF7FFFFFFF: dq 0xFFFFFFFF7FFFFFFF ; -2147483649
r64_7FFFFFFFFFFFFC00: dq 0x7FFFFFFFFFFFFC00 ; 9223372036854774784
r32_00000001: dq 0x0000000000000001 ; 1, upper 32 bits zero
vin_0: dd 0x3FC00000, 0xC0200000, 0x4EFFFFFF, 0x4F000000 ; 1.5, -2.5, 2147483520, 2^31
vexp_0: dd 0x00000002, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000 ; 2, -2, 2147483520, indefinite or -2147483648
vin_1: dd 0xCF000000, 0xCF000001, 0x5EFFFFFF, 0x5F000000 ; -2^31, -2147483904, 9223371487098961920, 2^63
vexp_1: dd 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_2: dd 0xDF000000, 0xDF000001, 0x7F7FFFFF, 0xFF7FFFFF ; -2^63, -9223373136366403584, +FLT_MAX, -FLT_MAX
vin_3: dd 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00000 ; +inf, -inf, +qNaN, -qNaN
vin_4: dd 0x7F800001, 0xC0000000, 0xC0800000, 0xC0C00000 ; +sNaN, -2, -4, -6
vexp_2: dd 0x80000000, 0xFFFFFFFE, 0xFFFFFFFC, 0xFFFFFFFA ; indefinite or -2147483648, -2, -4, -6
vin_5: dd 0x3F800000, 0x3FC00000, 0xC0200000, 0x4EFFFFFF ; 1, 1.5, -2.5, 2147483520
vexp_3: dd 0x00000001, 0x00000002, 0xFFFFFFFE, 0x7FFFFF80 ; 1, 2, -2, 2147483520
vin_6: dd 0x4F000000, 0xCF000000, 0xCF000001, 0x5EFFFFFF ; 2^31, -2^31, -2147483904, 9223371487098961920
vin_7: dd 0x5F000000, 0xDF000000, 0xDF000001, 0x7F7FFFFF ; 2^63, -2^63, -9223373136366403584, +FLT_MAX
vin_8: dd 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000 ; -FLT_MAX, +inf, -inf, +qNaN
vin_9: dd 0xFFC00000, 0x7F800001, 0x40400000, 0x40A00000 ; -qNaN, +sNaN, 3, 5
vexp_4: dd 0x80000000, 0x80000000, 0x00000003, 0x00000005 ; indefinite or -2147483648, indefinite or -2147483648, 3, 5
vexp_5: dd 0x00000001, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000 ; 1, -2, 2147483520, indefinite or -2147483648
vexp_6: dd 0x00000001, 0x00000001, 0xFFFFFFFE, 0x7FFFFF80 ; 1, 1, -2, 2147483520
vin_10: dq 0x3FF8000000000000, 0xC004000000000000 ; 1.5, -2.5
vexp_7: dd 0x00000002, 0xFFFFFFFE, 0x00000000, 0x00000000 ; 2, -2, 0, 0
vin_11: dq 0x41DFFFFFFFC00000, 0x41DFFFFFFFD9999A ; 2147483647, 2147483647.4
vexp_8: dd 0x7FFFFFFF, 0x7FFFFFFF, 0x00000000, 0x00000000 ; 2147483647, 2147483647, 0, 0
vin_12: dq 0x41DFFFFFFFE00000, 0x41DFFFFFFFE66666 ; 2147483647.5, 2147483647.6
vexp_9: dd 0x80000000, 0x80000000, 0x00000000, 0x00000000 ; indefinite or -2147483648, indefinite or -2147483648, 0, 0
vin_13: dq 0x41DFFFFFFFFFFFFF, 0x41E0000000000000 ; 2147483647.9999998, 2^31
vin_14: dq 0xC1E0000000000000, 0xC1E00000000CCCCD ; -2^31, -2147483648.4
vin_15: dq 0xC1E0000000100000, 0xC1E0000000133333 ; -2147483648.5, -2147483648.6
vin_16: dq 0xC1E00000001FFFFF, 0xC1E0000000200000 ; -2147483648.9999995, -2147483649
vin_17: dq 0x43DFFFFFFFFFFFFF, 0x43E0000000000000 ; 9223372036854774784, 2^63
vin_18: dq 0xC3E0000000000000, 0xC3E0000000000001 ; -2^63, -9223372036854777856
vin_19: dq 0x7FEFFFFFFFFFFFFF, 0xFFEFFFFFFFFFFFFF ; +DBL_MAX, -DBL_MAX
vin_20: dq 0x7FF0000000000000, 0xFFF0000000000000 ; +inf, -inf
vin_21: dq 0x7FF8000000000000, 0xFFF8000000000000 ; +qNaN, -qNaN
vin_22: dq 0x7FF0000000000001, 0xC000000000000000 ; +sNaN, -2
vexp_10: dd 0x80000000, 0xFFFFFFFE, 0x00000000, 0x00000000 ; indefinite or -2147483648, -2, 0, 0
vin_23: dq 0x3FF0000000000000, 0x3FF8000000000000 ; 1, 1.5
vexp_11: dd 0x00000001, 0x00000002, 0x00000000, 0x00000000 ; 1, 2, 0, 0
vin_24: dq 0xC004000000000000, 0x41DFFFFFFFC00000 ; -2.5, 2147483647
vexp_12: dd 0xFFFFFFFE, 0x7FFFFFFF, 0x00000000, 0x00000000 ; -2, 2147483647, 0, 0
vin_25: dq 0x41DFFFFFFFD9999A, 0x41DFFFFFFFE00000 ; 2147483647.4, 2147483647.5
vexp_13: dd 0x7FFFFFFF, 0x80000000, 0x00000000, 0x00000000 ; 2147483647, indefinite or -2147483648, 0, 0
vin_26: dq 0x41DFFFFFFFE66666, 0x41DFFFFFFFFFFFFF ; 2147483647.6, 2147483647.9999998
vin_27: dq 0x41E0000000000000, 0xC1E0000000000000 ; 2^31, -2^31
vin_28: dq 0xC1E00000000CCCCD, 0xC1E0000000100000 ; -2147483648.4, -2147483648.5
vin_29: dq 0xC1E0000000133333, 0xC1E00000001FFFFF ; -2147483648.6, -2147483648.9999995
vin_30: dq 0xC1E0000000200000, 0x43DFFFFFFFFFFFFF ; -2147483649, 9223372036854774784
vin_31: dq 0x43E0000000000000, 0xC3E0000000000000 ; 2^63, -2^63
vin_32: dq 0xC3E0000000000001, 0x7FEFFFFFFFFFFFFF ; -9223372036854777856, +DBL_MAX
vin_33: dq 0xFFEFFFFFFFFFFFFF, 0x7FF0000000000000 ; -DBL_MAX, +inf
vin_34: dq 0xFFF0000000000000, 0x7FF8000000000000 ; -inf, +qNaN
vin_35: dq 0xFFF8000000000000, 0x7FF0000000000001 ; -qNaN, +sNaN
vexp_14: dd 0x00000001, 0xFFFFFFFE, 0x00000000, 0x00000000 ; 1, -2, 0, 0
vexp_15: dd 0x00000001, 0x00000001, 0x00000000, 0x00000000 ; 1, 1, 0, 0
vin_36: dd 0x3FC00000, 0xC0200000 ; 1.5, -2.5
vexp_16: dq 0xFFFFFFFE00000002 ; 2, -2
vin_37: dd 0x4EFFFFFF, 0x4F000000 ; 2147483520, 2^31
vexp_17: dq 0x800000007FFFFF80 ; 2147483520, indefinite or -2147483648
vin_38: dd 0xCF000000, 0xCF000001 ; -2^31, -2147483904
vexp_18: dq 0x8000000080000000 ; indefinite or -2147483648, indefinite or -2147483648
vin_39: dd 0x5EFFFFFF, 0x5F000000 ; 9223371487098961920, 2^63
vin_40: dd 0xDF000000, 0xDF000001 ; -2^63, -9223373136366403584
vin_41: dd 0x7F7FFFFF, 0xFF7FFFFF ; +FLT_MAX, -FLT_MAX
vin_42: dd 0x7F800000, 0xFF800000 ; +inf, -inf
vin_43: dd 0x7FC00000, 0xFFC00000 ; +qNaN, -qNaN
vin_44: dd 0x7F800001, 0xC0000000 ; +sNaN, -2
vexp_19: dq 0xFFFFFFFE80000000 ; indefinite or -2147483648, -2
vin_45: dd 0x3F800000, 0x3FC00000 ; 1, 1.5
vexp_20: dq 0x0000000200000001 ; 1, 2
vin_46: dd 0xC0200000, 0x4EFFFFFF ; -2.5, 2147483520
vexp_21: dq 0x7FFFFF80FFFFFFFE ; -2, 2147483520
vin_47: dd 0x4F000000, 0xCF000000 ; 2^31, -2^31
vin_48: dd 0xCF000001, 0x5EFFFFFF ; -2147483904, 9223371487098961920
vin_49: dd 0x5F000000, 0xDF000000 ; 2^63, -2^63
vin_50: dd 0xDF000001, 0x7F7FFFFF ; -9223373136366403584, +FLT_MAX
vin_51: dd 0xFF7FFFFF, 0x7F800000 ; -FLT_MAX, +inf
vin_52: dd 0xFF800000, 0x7FC00000 ; -inf, +qNaN
vin_53: dd 0xFFC00000, 0x7F800001 ; -qNaN, +sNaN
vexp_22: dq 0xFFFFFFFE00000001 ; 1, -2
vexp_23: dq 0x0000000100000001 ; 1, 1
vexp_24: dq 0x7FFFFFFF7FFFFFFF ; 2147483647, 2147483647
vexp_25: dq 0x7FFFFFFFFFFFFFFE ; -2, 2147483647
vexp_26: dq 0x800000007FFFFFFF ; 2147483647, indefinite or -2147483648
vin_54: dd 0x3FC00000, 0xC0200000, 0x4EFFFFFF, 0x4F000000, 0xCF000000, 0xCF000001, 0x5EFFFFFF, 0x5F000000 ; 1.5, -2.5, 2147483520, 2^31, -2^31, -2147483904, 9223371487098961920, 2^63
vexp_27: dd 0x00000002, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 2, -2, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_55: dd 0xDF000000, 0xDF000001, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00000 ; -2^63, -9223373136366403584, +FLT_MAX, -FLT_MAX, +inf, -inf, +qNaN, -qNaN
vexp_28: dd 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_56: dd 0x7F800001, 0xC0000000, 0xC0800000, 0xC0C00000, 0xC1000000, 0xC0000000, 0xC0800000, 0xC0C00000 ; +sNaN, -2, -4, -6, -8, -2, -4, -6
vexp_29: dd 0x80000000, 0xFFFFFFFE, 0xFFFFFFFC, 0xFFFFFFFA, 0xFFFFFFF8, 0xFFFFFFFE, 0xFFFFFFFC, 0xFFFFFFFA ; indefinite or -2147483648, -2, -4, -6, -8, -2, -4, -6
vin_57: dd 0x3F800000, 0x3FC00000, 0xC0200000, 0x4EFFFFFF, 0x4F000000, 0xCF000000, 0xCF000001, 0x5EFFFFFF ; 1, 1.5, -2.5, 2147483520, 2^31, -2^31, -2147483904, 9223371487098961920
vexp_30: dd 0x00000001, 0x00000002, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 1, 2, -2, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_58: dd 0x5F000000, 0xDF000000, 0xDF000001, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000 ; 2^63, -2^63, -9223373136366403584, +FLT_MAX, -FLT_MAX, +inf, -inf, +qNaN
vin_59: dd 0xFFC00000, 0x7F800001, 0x40400000, 0x40A00000, 0x40E00000, 0x3F800000, 0x40400000, 0x40A00000 ; -qNaN, +sNaN, 3, 5, 7, 1, 3, 5
vexp_31: dd 0x80000000, 0x80000000, 0x00000003, 0x00000005, 0x00000007, 0x00000001, 0x00000003, 0x00000005 ; indefinite or -2147483648, indefinite or -2147483648, 3, 5, 7, 1, 3, 5
vexp_32: dd 0x00000001, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 1, -2, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vexp_33: dd 0x00000001, 0x00000001, 0xFFFFFFFE, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 1, 1, -2, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_60: dq 0x3FF8000000000000, 0xC004000000000000, 0x41DFFFFFFFC00000, 0x41DFFFFFFFD9999A ; 1.5, -2.5, 2147483647, 2147483647.4
vexp_34: dd 0x00000002, 0xFFFFFFFE, 0x7FFFFFFF, 0x7FFFFFFF ; 2, -2, 2147483647, 2147483647
vin_61: dq 0x41DFFFFFFFE00000, 0x41DFFFFFFFE66666, 0x41DFFFFFFFFFFFFF, 0x41E0000000000000 ; 2147483647.5, 2147483647.6, 2147483647.9999998, 2^31
vin_62: dq 0xC1E0000000000000, 0xC1E00000000CCCCD, 0xC1E0000000100000, 0xC1E0000000133333 ; -2^31, -2147483648.4, -2147483648.5, -2147483648.6
vin_63: dq 0xC1E00000001FFFFF, 0xC1E0000000200000, 0x43DFFFFFFFFFFFFF, 0x43E0000000000000 ; -2147483648.9999995, -2147483649, 9223372036854774784, 2^63
vin_64: dq 0xC3E0000000000000, 0xC3E0000000000001, 0x7FEFFFFFFFFFFFFF, 0xFFEFFFFFFFFFFFFF ; -2^63, -9223372036854777856, +DBL_MAX, -DBL_MAX
vin_65: dq 0x7FF0000000000000, 0xFFF0000000000000, 0x7FF8000000000000, 0xFFF8000000000000 ; +inf, -inf, +qNaN, -qNaN
vin_66: dq 0x7FF0000000000001, 0xC000000000000000, 0xC010000000000000, 0xC000000000000000 ; +sNaN, -2, -4, -2
vexp_35: dd 0x80000000, 0xFFFFFFFE, 0xFFFFFFFC, 0xFFFFFFFE ; indefinite or -2147483648, -2, -4, -2
vin_67: dq 0x3FF0000000000000, 0x3FF8000000000000, 0xC004000000000000, 0x41DFFFFFFFC00000 ; 1, 1.5, -2.5, 2147483647
vexp_36: dd 0x00000001, 0x00000002, 0xFFFFFFFE, 0x7FFFFFFF ; 1, 2, -2, 2147483647
vin_68: dq 0x41DFFFFFFFD9999A, 0x41DFFFFFFFE00000, 0x41DFFFFFFFE66666, 0x41DFFFFFFFFFFFFF ; 2147483647.4, 2147483647.5, 2147483647.6, 2147483647.9999998
vexp_37: dd 0x7FFFFFFF, 0x80000000, 0x80000000, 0x80000000 ; 2147483647, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vin_69: dq 0x41E0000000000000, 0xC1E0000000000000, 0xC1E00000000CCCCD, 0xC1E0000000100000 ; 2^31, -2^31, -2147483648.4, -2147483648.5
vin_70: dq 0xC1E0000000133333, 0xC1E00000001FFFFF, 0xC1E0000000200000, 0x43DFFFFFFFFFFFFF ; -2147483648.6, -2147483648.9999995, -2147483649, 9223372036854774784
vin_71: dq 0x43E0000000000000, 0xC3E0000000000000, 0xC3E0000000000001, 0x7FEFFFFFFFFFFFFF ; 2^63, -2^63, -9223372036854777856, +DBL_MAX
vin_72: dq 0xFFEFFFFFFFFFFFFF, 0x7FF0000000000000, 0xFFF0000000000000, 0x7FF8000000000000 ; -DBL_MAX, +inf, -inf, +qNaN
vin_73: dq 0xFFF8000000000000, 0x7FF0000000000001, 0x4008000000000000, 0x3FF0000000000000 ; -qNaN, +sNaN, 3, 1
vexp_38: dd 0x80000000, 0x80000000, 0x00000003, 0x00000001 ; indefinite or -2147483648, indefinite or -2147483648, 3, 1
vexp_39: dd 0x00000001, 0xFFFFFFFE, 0x7FFFFFFF, 0x7FFFFFFF ; 1, -2, 2147483647, 2147483647
vexp_40: dd 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x80000000 ; 2147483647, 2147483647, 2147483647, indefinite or -2147483648
vexp_41: dd 0x00000001, 0x00000001, 0xFFFFFFFE, 0x7FFFFFFF ; 1, 1, -2, 2147483647
vexp_42: dd 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF ; 2147483647, 2147483647, 2147483647, 2147483647
vin_74: dd 0xBECCCCCD, 0x00000000, 0x00000000, 0x00000000 ; -0.4, +0.0, +0.0, +0.0
vexp_43: dd 0x80000000, 0x00000000, 0x00000000, 0x00000000 ; -0.0, +0.0, +0.0, +0.0
vin_75: dd 0x3F000000, 0x00000000, 0x00000000, 0x00000000 ; 0.5, +0.0, +0.0, +0.0
vexp_44: dd 0x00000000, 0x00000000, 0x00000000, 0x00000000 ; +0.0, +0.0, +0.0, +0.0
vin_76: dd 0xBF000000, 0x00000000, 0x00000000, 0x00000000 ; -0.5, +0.0, +0.0, +0.0
vin_77: dd 0x40200000, 0x00000000, 0x00000000, 0x00000000 ; 2.5, +0.0, +0.0, +0.0
vexp_45: dd 0x40000000, 0x00000000, 0x00000000, 0x00000000 ; 2, +0.0, +0.0, +0.0
vexp_46: dd 0xC0000000, 0x00000000, 0x00000000, 0x00000000 ; -2, +0.0, +0.0, +0.0
vin_78: dd 0x4AFFFFFF, 0x00000000, 0x00000000, 0x00000000 ; 8388607.5, +0.0, +0.0, +0.0
vexp_47: dd 0x4B000000, 0x00000000, 0x00000000, 0x00000000 ; 2^23, +0.0, +0.0, +0.0
vin_79: dd 0xCAFFFFFF, 0x00000000, 0x00000000, 0x00000000 ; -8388607.5, +0.0, +0.0, +0.0
vexp_48: dd 0xCB000000, 0x00000000, 0x00000000, 0x00000000 ; -2^23, +0.0, +0.0, +0.0
vin_80: dd 0x4B000001, 0x00000000, 0x00000000, 0x00000000 ; 8388609, +0.0, +0.0, +0.0
vexp_49: dd 0xBF800000, 0x00000000, 0x00000000, 0x00000000 ; -1, +0.0, +0.0, +0.0
vexp_50: dd 0xC0400000, 0x00000000, 0x00000000, 0x00000000 ; -3, +0.0, +0.0, +0.0
vexp_51: dd 0x4AFFFFFE, 0x00000000, 0x00000000, 0x00000000 ; 8388607, +0.0, +0.0, +0.0
vexp_52: dd 0x3F800000, 0x00000000, 0x00000000, 0x00000000 ; 1, +0.0, +0.0, +0.0
vexp_53: dd 0x40400000, 0x00000000, 0x00000000, 0x00000000 ; 3, +0.0, +0.0, +0.0
vexp_54: dd 0xCAFFFFFE, 0x00000000, 0x00000000, 0x00000000 ; -8388607, +0.0, +0.0, +0.0
vin_81: dq 0xBFD999999999999A, 0x0000000000000000 ; -0.4, +0.0
vexp_55: dq 0x8000000000000000, 0x0000000000000000 ; -0.0, +0.0
vin_82: dq 0x3FE0000000000000, 0x0000000000000000 ; 0.5, +0.0
vexp_56: dq 0x0000000000000000, 0x0000000000000000 ; +0.0, +0.0
vin_83: dq 0xBFE0000000000000, 0x0000000000000000 ; -0.5, +0.0
vin_84: dq 0x4004000000000000, 0x0000000000000000 ; 2.5, +0.0
vexp_57: dq 0x4000000000000000, 0x0000000000000000 ; 2, +0.0
vexp_58: dq 0xC000000000000000, 0x0000000000000000 ; -2, +0.0
vin_85: dq 0x432FFFFFFFFFFFFF, 0x0000000000000000 ; 4503599627370495.5, +0.0
vexp_59: dq 0x4330000000000000, 0x0000000000000000 ; 2^52, +0.0
vin_86: dq 0xC32FFFFFFFFFFFFF, 0x0000000000000000 ; -4503599627370495.5, +0.0
vexp_60: dq 0xC330000000000000, 0x0000000000000000 ; -2^52, +0.0
vin_87: dq 0x4330000000000001, 0x0000000000000000 ; 4503599627370497, +0.0
vexp_61: dq 0xBFF0000000000000, 0x0000000000000000 ; -1, +0.0
vexp_62: dq 0xC008000000000000, 0x0000000000000000 ; -3, +0.0
vexp_63: dq 0x432FFFFFFFFFFFFE, 0x0000000000000000 ; 4503599627370495, +0.0
vexp_64: dq 0x3FF0000000000000, 0x0000000000000000 ; 1, +0.0
vexp_65: dq 0x4008000000000000, 0x0000000000000000 ; 3, +0.0
vexp_66: dq 0xC32FFFFFFFFFFFFE, 0x0000000000000000 ; -4503599627370495, +0.0
vin_88: dd 0xBECCCCCD, 0x3F000000, 0xBF000000, 0x40200000 ; -0.4, 0.5, -0.5, 2.5
vexp_67: dd 0x80000000, 0x00000000, 0x80000000, 0x40000000 ; -0.0, +0.0, -0.0, 2
vin_89: dd 0xC0200000, 0x4AFFFFFF, 0xCAFFFFFF, 0x4B000000 ; -2.5, 8388607.5, -8388607.5, 2^23
vexp_68: dd 0xC0000000, 0x4B000000, 0xCB000000, 0x4B000000 ; -2, 2^23, -2^23, 2^23
vin_90: dd 0x4B000001, 0x4EFFFFFF, 0x4F000000, 0x5F000000 ; 8388609, 2147483520, 2^31, 2^63
vin_91: dd 0x7F7FFFFF, 0x7F800000, 0xFF800000, 0xC0800000 ; +FLT_MAX, +inf, -inf, -4
vin_92: dd 0x3F800000, 0xBECCCCCD, 0x3F000000, 0xBF000000 ; 1, -0.4, 0.5, -0.5
vexp_69: dd 0x3F800000, 0x80000000, 0x00000000, 0x80000000 ; 1, -0.0, +0.0, -0.0
vin_93: dd 0x40200000, 0xC0200000, 0x4AFFFFFF, 0xCAFFFFFF ; 2.5, -2.5, 8388607.5, -8388607.5
vexp_70: dd 0x40000000, 0xC0000000, 0x4B000000, 0xCB000000 ; 2, -2, 2^23, -2^23
vin_94: dd 0x4B000000, 0x4B000001, 0x4EFFFFFF, 0x4F000000 ; 2^23, 8388609, 2147483520, 2^31
vin_95: dd 0x5F000000, 0x7F7FFFFF, 0x7F800000, 0xFF800000 ; 2^63, +FLT_MAX, +inf, -inf
vexp_71: dd 0xBF800000, 0x00000000, 0xBF800000, 0x40000000 ; -1, +0.0, -1, 2
vexp_72: dd 0xC0400000, 0x4AFFFFFE, 0xCB000000, 0x4B000000 ; -3, 8388607, -2^23, 2^23
vexp_73: dd 0x3F800000, 0xBF800000, 0x00000000, 0xBF800000 ; 1, -1, +0.0, -1
vexp_74: dd 0x40000000, 0xC0400000, 0x4AFFFFFE, 0xCB000000 ; 2, -3, 8388607, -2^23
vexp_75: dd 0x80000000, 0x3F800000, 0x80000000, 0x40400000 ; -0.0, 1, -0.0, 3
vexp_76: dd 0xC0000000, 0x4B000000, 0xCAFFFFFE, 0x4B000000 ; -2, 2^23, -8388607, 2^23
vexp_77: dd 0x3F800000, 0x80000000, 0x3F800000, 0x80000000 ; 1, -0.0, 1, -0.0
vexp_78: dd 0x40400000, 0xC0000000, 0x4B000000, 0xCAFFFFFE ; 3, -2, 2^23, -8388607
vexp_79: dd 0xC0000000, 0x4AFFFFFE, 0xCAFFFFFE, 0x4B000000 ; -2, 8388607, -8388607, 2^23
vexp_80: dd 0x40000000, 0xC0000000, 0x4AFFFFFE, 0xCAFFFFFE ; 2, -2, 8388607, -8388607
vin_96: dq 0xBFD999999999999A, 0x3FE0000000000000 ; -0.4, 0.5
vin_97: dq 0xBFE0000000000000, 0x4004000000000000 ; -0.5, 2.5
vexp_81: dq 0x8000000000000000, 0x4000000000000000 ; -0.0, 2
vin_98: dq 0xC004000000000000, 0x432FFFFFFFFFFFFF ; -2.5, 4503599627370495.5
vexp_82: dq 0xC000000000000000, 0x4330000000000000 ; -2, 2^52
vin_99: dq 0xC32FFFFFFFFFFFFF, 0x4330000000000000 ; -4503599627370495.5, 2^52
vexp_83: dq 0xC330000000000000, 0x4330000000000000 ; -2^52, 2^52
vin_100: dq 0x4330000000000001, 0x41DFFFFFFFE00000 ; 4503599627370497, 2147483647.5
vexp_84: dq 0x4330000000000001, 0x41E0000000000000 ; 4503599627370497, 2^31
vin_101: dq 0x41E0000000000000, 0xC1E0000000100000 ; 2^31, -2147483648.5
vin_102: dq 0x43E0000000000000, 0x7FEFFFFFFFFFFFFF ; 2^63, +DBL_MAX
vin_103: dq 0x3FF0000000000000, 0xBFD999999999999A ; 1, -0.4
vexp_85: dq 0x3FF0000000000000, 0x8000000000000000 ; 1, -0.0
vin_104: dq 0x3FE0000000000000, 0xBFE0000000000000 ; 0.5, -0.5
vexp_86: dq 0x0000000000000000, 0x8000000000000000 ; +0.0, -0.0
vin_105: dq 0x4004000000000000, 0xC004000000000000 ; 2.5, -2.5
vexp_87: dq 0x4000000000000000, 0xC000000000000000 ; 2, -2
vin_106: dq 0x432FFFFFFFFFFFFF, 0xC32FFFFFFFFFFFFF ; 4503599627370495.5, -4503599627370495.5
vexp_88: dq 0x4330000000000000, 0xC330000000000000 ; 2^52, -2^52
vin_107: dq 0x4330000000000000, 0x4330000000000001 ; 2^52, 4503599627370497
vin_108: dq 0x41DFFFFFFFE00000, 0x41E0000000000000 ; 2147483647.5, 2^31
vexp_89: dq 0x41E0000000000000, 0x41E0000000000000 ; 2^31, 2^31
vin_109: dq 0xC1E0000000100000, 0x43E0000000000000 ; -2147483648.5, 2^63
vexp_90: dq 0xC1E0000000000000, 0x43E0000000000000 ; -2^31, 2^63
vin_110: dq 0x7FEFFFFFFFFFFFFF, 0x7FF0000000000000 ; +DBL_MAX, +inf
vin_111: dq 0xFFF0000000000000, 0xC000000000000000 ; -inf, -2
vexp_91: dq 0xBFF0000000000000, 0x4000000000000000 ; -1, 2
vexp_92: dq 0xC008000000000000, 0x432FFFFFFFFFFFFE ; -3, 4503599627370495
vexp_93: dq 0x4330000000000001, 0x41DFFFFFFFC00000 ; 4503599627370497, 2147483647
vexp_94: dq 0x41E0000000000000, 0xC1E0000000200000 ; 2^31, -2147483649
vexp_95: dq 0x3FF0000000000000, 0xBFF0000000000000 ; 1, -1
vexp_96: dq 0x0000000000000000, 0xBFF0000000000000 ; +0.0, -1
vexp_97: dq 0x4000000000000000, 0xC008000000000000 ; 2, -3
vexp_98: dq 0x432FFFFFFFFFFFFE, 0xC330000000000000 ; 4503599627370495, -2^52
vexp_99: dq 0x41DFFFFFFFC00000, 0x41E0000000000000 ; 2147483647, 2^31
vexp_100: dq 0xC1E0000000200000, 0x43E0000000000000 ; -2147483649, 2^63
vexp_101: dq 0x8000000000000000, 0x3FF0000000000000 ; -0.0, 1
vexp_102: dq 0x8000000000000000, 0x4008000000000000 ; -0.0, 3
vexp_103: dq 0xC32FFFFFFFFFFFFE, 0x4330000000000000 ; -4503599627370495, 2^52
vexp_104: dq 0x4008000000000000, 0xC000000000000000 ; 3, -2
vexp_105: dq 0x4330000000000000, 0xC32FFFFFFFFFFFFE ; 2^52, -4503599627370495
vexp_106: dq 0xC000000000000000, 0x432FFFFFFFFFFFFE ; -2, 4503599627370495
vexp_107: dq 0x432FFFFFFFFFFFFE, 0xC32FFFFFFFFFFFFE ; 4503599627370495, -4503599627370495
vin_112: dd 0xBECCCCCD, 0x3F000000, 0xBF000000, 0x40200000, 0xC0200000, 0x4AFFFFFF, 0xCAFFFFFF, 0x4B000000 ; -0.4, 0.5, -0.5, 2.5, -2.5, 8388607.5, -8388607.5, 2^23
vexp_108: dd 0x80000000, 0x00000000, 0x80000000, 0x40000000, 0xC0000000, 0x4B000000, 0xCB000000, 0x4B000000 ; -0.0, +0.0, -0.0, 2, -2, 2^23, -2^23, 2^23
vin_113: dd 0x4B000001, 0x4EFFFFFF, 0x4F000000, 0x5F000000, 0x7F7FFFFF, 0x7F800000, 0xFF800000, 0xC1000000 ; 8388609, 2147483520, 2^31, 2^63, +FLT_MAX, +inf, -inf, -8
vin_114: dd 0x3F800000, 0xBECCCCCD, 0x3F000000, 0xBF000000, 0x40200000, 0xC0200000, 0x4AFFFFFF, 0xCAFFFFFF ; 1, -0.4, 0.5, -0.5, 2.5, -2.5, 8388607.5, -8388607.5
vexp_109: dd 0x3F800000, 0x80000000, 0x00000000, 0x80000000, 0x40000000, 0xC0000000, 0x4B000000, 0xCB000000 ; 1, -0.0, +0.0, -0.0, 2, -2, 2^23, -2^23
vin_115: dd 0x4B000000, 0x4B000001, 0x4EFFFFFF, 0x4F000000, 0x5F000000, 0x7F7FFFFF, 0x7F800000, 0xFF800000 ; 2^23, 8388609, 2147483520, 2^31, 2^63, +FLT_MAX, +inf, -inf
vexp_110: dd 0xBF800000, 0x00000000, 0xBF800000, 0x40000000, 0xC0400000, 0x4AFFFFFE, 0xCB000000, 0x4B000000 ; -1, +0.0, -1, 2, -3, 8388607, -2^23, 2^23
vexp_111: dd 0x3F800000, 0xBF800000, 0x00000000, 0xBF800000, 0x40000000, 0xC0400000, 0x4AFFFFFE, 0xCB000000 ; 1, -1, +0.0, -1, 2, -3, 8388607, -2^23
vexp_112: dd 0x80000000, 0x3F800000, 0x80000000, 0x40400000, 0xC0000000, 0x4B000000, 0xCAFFFFFE, 0x4B000000 ; -0.0, 1, -0.0, 3, -2, 2^23, -8388607, 2^23
vexp_113: dd 0x3F800000, 0x80000000, 0x3F800000, 0x80000000, 0x40400000, 0xC0000000, 0x4B000000, 0xCAFFFFFE ; 1, -0.0, 1, -0.0, 3, -2, 2^23, -8388607
vexp_114: dd 0x80000000, 0x00000000, 0x80000000, 0x40000000, 0xC0000000, 0x4AFFFFFE, 0xCAFFFFFE, 0x4B000000 ; -0.0, +0.0, -0.0, 2, -2, 8388607, -8388607, 2^23
vexp_115: dd 0x3F800000, 0x80000000, 0x00000000, 0x80000000, 0x40000000, 0xC0000000, 0x4AFFFFFE, 0xCAFFFFFE ; 1, -0.0, +0.0, -0.0, 2, -2, 8388607, -8388607
vin_116: dq 0xBFD999999999999A, 0x3FE0000000000000, 0xBFE0000000000000, 0x4004000000000000 ; -0.4, 0.5, -0.5, 2.5
vexp_116: dq 0x8000000000000000, 0x0000000000000000, 0x8000000000000000, 0x4000000000000000 ; -0.0, +0.0, -0.0, 2
vin_117: dq 0xC004000000000000, 0x432FFFFFFFFFFFFF, 0xC32FFFFFFFFFFFFF, 0x4330000000000000 ; -2.5, 4503599627370495.5, -4503599627370495.5, 2^52
vexp_117: dq 0xC000000000000000, 0x4330000000000000, 0xC330000000000000, 0x4330000000000000 ; -2, 2^52, -2^52, 2^52
vin_118: dq 0x4330000000000001, 0x41DFFFFFFFE00000, 0x41E0000000000000, 0xC1E0000000100000 ; 4503599627370497, 2147483647.5, 2^31, -2147483648.5
vexp_118: dq 0x4330000000000001, 0x41E0000000000000, 0x41E0000000000000, 0xC1E0000000000000 ; 4503599627370497, 2^31, 2^31, -2^31
vin_119: dq 0x43E0000000000000, 0x7FEFFFFFFFFFFFFF, 0x7FF0000000000000, 0xFFF0000000000000 ; 2^63, +DBL_MAX, +inf, -inf
vin_120: dq 0x3FF0000000000000, 0xBFD999999999999A, 0x3FE0000000000000, 0xBFE0000000000000 ; 1, -0.4, 0.5, -0.5
vexp_119: dq 0x3FF0000000000000, 0x8000000000000000, 0x0000000000000000, 0x8000000000000000 ; 1, -0.0, +0.0, -0.0
vin_121: dq 0x4004000000000000, 0xC004000000000000, 0x432FFFFFFFFFFFFF, 0xC32FFFFFFFFFFFFF ; 2.5, -2.5, 4503599627370495.5, -4503599627370495.5
vexp_120: dq 0x4000000000000000, 0xC000000000000000, 0x4330000000000000, 0xC330000000000000 ; 2, -2, 2^52, -2^52
vin_122: dq 0x4330000000000000, 0x4330000000000001, 0x41DFFFFFFFE00000, 0x41E0000000000000 ; 2^52, 4503599627370497, 2147483647.5, 2^31
vexp_121: dq 0x4330000000000000, 0x4330000000000001, 0x41E0000000000000, 0x41E0000000000000 ; 2^52, 4503599627370497, 2^31, 2^31
vin_123: dq 0xC1E0000000100000, 0x43E0000000000000, 0x7FEFFFFFFFFFFFFF, 0x7FF0000000000000 ; -2147483648.5, 2^63, +DBL_MAX, +inf
vexp_122: dq 0xC1E0000000000000, 0x43E0000000000000, 0x7FEFFFFFFFFFFFFF, 0x7FF0000000000000 ; -2^31, 2^63, +DBL_MAX, +inf
vin_124: dq 0xFFF0000000000000, 0xC000000000000000, 0xC010000000000000, 0xC000000000000000 ; -inf, -2, -4, -2
vexp_123: dq 0xBFF0000000000000, 0x0000000000000000, 0xBFF0000000000000, 0x4000000000000000 ; -1, +0.0, -1, 2
vexp_124: dq 0xC008000000000000, 0x432FFFFFFFFFFFFE, 0xC330000000000000, 0x4330000000000000 ; -3, 4503599627370495, -2^52, 2^52
vexp_125: dq 0x4330000000000001, 0x41DFFFFFFFC00000, 0x41E0000000000000, 0xC1E0000000200000 ; 4503599627370497, 2147483647, 2^31, -2147483649
vexp_126: dq 0x3FF0000000000000, 0xBFF0000000000000, 0x0000000000000000, 0xBFF0000000000000 ; 1, -1, +0.0, -1
vexp_127: dq 0x4000000000000000, 0xC008000000000000, 0x432FFFFFFFFFFFFE, 0xC330000000000000 ; 2, -3, 4503599627370495, -2^52
vexp_128: dq 0x4330000000000000, 0x4330000000000001, 0x41DFFFFFFFC00000, 0x41E0000000000000 ; 2^52, 4503599627370497, 2147483647, 2^31
vexp_129: dq 0xC1E0000000200000, 0x43E0000000000000, 0x7FEFFFFFFFFFFFFF, 0x7FF0000000000000 ; -2147483649, 2^63, +DBL_MAX, +inf
vexp_130: dq 0x8000000000000000, 0x3FF0000000000000, 0x8000000000000000, 0x4008000000000000 ; -0.0, 1, -0.0, 3
vexp_131: dq 0xC000000000000000, 0x4330000000000000, 0xC32FFFFFFFFFFFFE, 0x4330000000000000 ; -2, 2^52, -4503599627370495, 2^52
vexp_132: dq 0x3FF0000000000000, 0x8000000000000000, 0x3FF0000000000000, 0x8000000000000000 ; 1, -0.0, 1, -0.0
vexp_133: dq 0x4008000000000000, 0xC000000000000000, 0x4330000000000000, 0xC32FFFFFFFFFFFFE ; 3, -2, 2^52, -4503599627370495
vexp_134: dq 0xC000000000000000, 0x432FFFFFFFFFFFFE, 0xC32FFFFFFFFFFFFE, 0x4330000000000000 ; -2, 4503599627370495, -4503599627370495, 2^52
vexp_135: dq 0x4330000000000001, 0x41DFFFFFFFC00000, 0x41E0000000000000, 0xC1E0000000000000 ; 4503599627370497, 2147483647, 2^31, -2^31
vexp_136: dq 0x4000000000000000, 0xC000000000000000, 0x432FFFFFFFFFFFFE, 0xC32FFFFFFFFFFFFE ; 2, -2, 4503599627370495, -4503599627370495
r32_FFFFFFFD: dq 0x00000000FFFFFFFD ; -3, upper 32 bits zero
r64_FFFFFFFFFFFFFFFD: dq 0xFFFFFFFFFFFFFFFD ; -3
vexp_137: dd 0x00000001, 0xFFFFFFFD, 0x7FFFFF80, 0x80000000 ; 1, -3, 2147483520, indefinite or -2147483648
vexp_138: dd 0x00000001, 0x00000001, 0xFFFFFFFD, 0x7FFFFF80 ; 1, 1, -3, 2147483520
vexp_139: dd 0x00000001, 0xFFFFFFFD, 0x00000000, 0x00000000 ; 1, -3, 0, 0
vexp_140: dd 0xFFFFFFFD, 0x7FFFFFFF, 0x00000000, 0x00000000 ; -3, 2147483647, 0, 0
vexp_141: dq 0xFFFFFFFD00000001 ; 1, -3
vexp_142: dq 0x7FFFFF80FFFFFFFD ; -3, 2147483520
vexp_143: dq 0x7FFFFFFFFFFFFFFD ; -3, 2147483647
vexp_144: dd 0x00000001, 0xFFFFFFFD, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 1, -3, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vexp_145: dd 0x00000001, 0x00000001, 0xFFFFFFFD, 0x7FFFFF80, 0x80000000, 0x80000000, 0x80000000, 0x80000000 ; 1, 1, -3, 2147483520, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648, indefinite or -2147483648
vexp_146: dd 0x00000001, 0xFFFFFFFD, 0x7FFFFFFF, 0x7FFFFFFF ; 1, -3, 2147483647, 2147483647
vexp_147: dd 0x00000001, 0x00000001, 0xFFFFFFFD, 0x7FFFFFFF ; 1, 1, -3, 2147483647
vexp_148: dd 0x00000002, 0xFFFFFFFE, 0x7FFFFFFF, 0x80000000 ; 2, -2, 2147483647, indefinite or -2147483648
