#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum sf_register {
    SF_REGISTER_INVALID,

    SF_REGISTER_RAX,
    SF_REGISTER_EAX,
    SF_REGISTER_AX,
    SF_REGISTER_AL,

    SF_REGISTER_RBX,
    SF_REGISTER_EBX,
    SF_REGISTER_BX,
    SF_REGISTER_BL,

    SF_REGISTER_RCX,
    SF_REGISTER_ECX,
    SF_REGISTER_CX,
    SF_REGISTER_CL,

    SF_REGISTER_RDX,
    SF_REGISTER_EDX,
    SF_REGISTER_DX,
    SF_REGISTER_DL,

    SF_REGISTER_RSI,
    SF_REGISTER_ESI,
    SF_REGISTER_SI,
    SF_REGISTER_SIL,

    SF_REGISTER_RDI,
    SF_REGISTER_EDI,
    SF_REGISTER_DI,
    SF_REGISTER_DIL,

    SF_REGISTER_RBP,
    SF_REGISTER_EBP,
    SF_REGISTER_BP,
    SF_REGISTER_BPL,

    SF_REGISTER_RSP,
    SF_REGISTER_ESP,
    SF_REGISTER_SP,
    SF_REGISTER_SPL,

    SF_REGISTER_R8,
    SF_REGISTER_R8D,
    SF_REGISTER_R8W,
    SF_REGISTER_R8B,

    SF_REGISTER_R9,
    SF_REGISTER_R9D,
    SF_REGISTER_R9W,
    SF_REGISTER_R9B,

    SF_REGISTER_R10,
    SF_REGISTER_R10D,
    SF_REGISTER_R10W,
    SF_REGISTER_R10B,

    SF_REGISTER_R11,
    SF_REGISTER_R11D,
    SF_REGISTER_R11W,
    SF_REGISTER_R11B,

    SF_REGISTER_R12,
    SF_REGISTER_R12D,
    SF_REGISTER_R12W,
    SF_REGISTER_R12B,

    SF_REGISTER_R13,
    SF_REGISTER_R13D,
    SF_REGISTER_R13W,
    SF_REGISTER_R13B,

    SF_REGISTER_R14,
    SF_REGISTER_R14D,
    SF_REGISTER_R14W,
    SF_REGISTER_R14B,

    SF_REGISTER_R15,
    SF_REGISTER_R15D,
    SF_REGISTER_R15W,
    SF_REGISTER_R15B,

    SF_REGISTER_XMM0,
    SF_REGISTER_XMM1,
    SF_REGISTER_XMM2,
    SF_REGISTER_XMM3,
    SF_REGISTER_XMM4,
    SF_REGISTER_XMM5,
    SF_REGISTER_XMM6,
    SF_REGISTER_XMM7,
    SF_REGISTER_XMM8,
    SF_REGISTER_XMM9,
    SF_REGISTER_XMM10,
    SF_REGISTER_XMM11,
    SF_REGISTER_XMM12,
    SF_REGISTER_XMM13,
    SF_REGISTER_XMM14,
    SF_REGISTER_XMM15,

    SF_REGISTER_COUNT,
} sf_register;

typedef enum sf_size_prefix {
    SF_SIZE_PREFIX_BYTE,
    SF_SIZE_PREFIX_WORD,
    SF_SIZE_PREFIX_DWORD,
    SF_SIZE_PREFIX_QWORD,

    SF_SIZE_PREFIX_COUNT,
} sf_size_prefix;

static const char *const sf_register_string[SF_REGISTER_COUNT] = {
    [SF_REGISTER_RAX] = "rax",     [SF_REGISTER_EAX] = "eax",
    [SF_REGISTER_AX] = "ax",       [SF_REGISTER_AL] = "al",
    [SF_REGISTER_RBX] = "rbx",     [SF_REGISTER_EBX] = "ebx",
    [SF_REGISTER_BX] = "bx",       [SF_REGISTER_BL] = "bl",
    [SF_REGISTER_RCX] = "rcx",     [SF_REGISTER_ECX] = "ecx",
    [SF_REGISTER_CX] = "cx",       [SF_REGISTER_CL] = "cl",
    [SF_REGISTER_RDX] = "rdx",     [SF_REGISTER_EDX] = "edx",
    [SF_REGISTER_DX] = "dx",       [SF_REGISTER_DL] = "dl",

    [SF_REGISTER_RSI] = "rsi",     [SF_REGISTER_ESI] = "edi",
    [SF_REGISTER_SI] = "si",       [SF_REGISTER_SIL] = "sil",
    [SF_REGISTER_RDI] = "rdi",     [SF_REGISTER_EDI] = "edi",
    [SF_REGISTER_DI] = "di",       [SF_REGISTER_DIL] = "dil",

    [SF_REGISTER_RBP] = "rbp",     [SF_REGISTER_EBP] = "ebp",
    [SF_REGISTER_BP] = "bp",       [SF_REGISTER_BPL] = "bpl",
    [SF_REGISTER_RSP] = "rsp",     [SF_REGISTER_ESP] = "esp",
    [SF_REGISTER_SP] = "sp",       [SF_REGISTER_SPL] = "spl",

    [SF_REGISTER_R8] = "r8",       [SF_REGISTER_R8D] = "r8d",
    [SF_REGISTER_R8W] = "r8w",     [SF_REGISTER_R8B] = "r8b",
    [SF_REGISTER_R9] = "r9",       [SF_REGISTER_R9D] = "r9d",
    [SF_REGISTER_R9W] = "r9w",     [SF_REGISTER_R9B] = "r9b",
    [SF_REGISTER_R10] = "r10",     [SF_REGISTER_R10D] = "r10d",
    [SF_REGISTER_R10W] = "r10w",   [SF_REGISTER_R10B] = "r10b",
    [SF_REGISTER_R11] = "r11",     [SF_REGISTER_R11D] = "r11d",
    [SF_REGISTER_R11W] = "r11w",   [SF_REGISTER_R11B] = "r11b",
    [SF_REGISTER_R12] = "r12",     [SF_REGISTER_R12D] = "r12d",
    [SF_REGISTER_R12W] = "r12w",   [SF_REGISTER_R12B] = "r12b",
    [SF_REGISTER_R13] = "r13",     [SF_REGISTER_R13D] = "r13d",
    [SF_REGISTER_R13W] = "r13w",   [SF_REGISTER_R13B] = "r13b",
    [SF_REGISTER_R14] = "r14",     [SF_REGISTER_R14D] = "r14d",
    [SF_REGISTER_R14W] = "r14w",   [SF_REGISTER_R14B] = "r14b",
    [SF_REGISTER_R15] = "r15",     [SF_REGISTER_R15D] = "r15d",
    [SF_REGISTER_R15W] = "r15w",   [SF_REGISTER_R15B] = "r15b",

    [SF_REGISTER_XMM0] = "xmm0",   [SF_REGISTER_XMM1] = "xmm1",
    [SF_REGISTER_XMM2] = "xmm2",   [SF_REGISTER_XMM3] = "xmm3",
    [SF_REGISTER_XMM4] = "xmm4",   [SF_REGISTER_XMM5] = "xmm5",
    [SF_REGISTER_XMM6] = "xmm6",   [SF_REGISTER_XMM7] = "xmm7",
    [SF_REGISTER_XMM8] = "xmm8",   [SF_REGISTER_XMM9] = "xmm9",
    [SF_REGISTER_XMM10] = "xmm10", [SF_REGISTER_XMM11] = "xmm11",
    [SF_REGISTER_XMM12] = "xmm12", [SF_REGISTER_XMM13] = "xmm13",
    [SF_REGISTER_XMM14] = "xmm14", [SF_REGISTER_XMM15] = "xmm15"
};

static const char *const sf_size_prefix_string[SF_SIZE_PREFIX_COUNT] = {
    [SF_SIZE_PREFIX_BYTE] = "BYTE",
    [SF_SIZE_PREFIX_WORD] = "WORD",
    [SF_SIZE_PREFIX_DWORD] = "DWORD",
    [SF_SIZE_PREFIX_QWORD] = "QWORD",
};

sf_register sf_register_from_size(uint8_t size, bool is_float);
sf_register sf_register_counter_from_size(uint8_t size);
sf_size_prefix sf_size_prefix_from_size(uint8_t size);

sf_register sf_register_param(uint8_t index, uint8_t size);
