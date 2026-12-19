/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
/* libvpx's x87 control-word helpers for Windows x64 (vpx_ports/x86.h), which
   upstream builds from vpx_ports/float_control_word.asm. Summit's clang-cl
   build has no assembler for libvpx, and clang accepts GCC inline assembly (#606). */

void vpx_winx64_fldcw(unsigned short mode)
{
    __asm__ volatile("fldcw %0" : : "m"(mode));
}

unsigned short vpx_winx64_fstcw(void)
{
    unsigned short mode;
    __asm__ volatile("fstcw %0" : "=m"(mode));
    return mode;
}
