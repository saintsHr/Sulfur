#include "sulfur/pipeline/backend/codegen/register.h"

sf_register sf_register_from_size(uint8_t size, bool is_float) {
    if (is_float) {
        switch (size) {
            case 4:
            case 8:
                return SF_REGISTER_XMM0;

            default:
                return SF_REGISTER_INVALID;
        }
    } else {
        switch (size) {
            case 1:
                return SF_REGISTER_AL;
            case 2:
                return SF_REGISTER_AX;
            case 4:
                return SF_REGISTER_EAX;
            case 8:
                return SF_REGISTER_RAX;

            default:
                return SF_REGISTER_RAX;
        }
    }
}

sf_register sf_register_counter_from_size(uint8_t size) {
    switch (size) {
        case 1:
            return SF_REGISTER_CL;
        case 2:
            return SF_REGISTER_CX;
        case 4:
            return SF_REGISTER_ECX;
        case 8:
            return SF_REGISTER_RCX;

        default:
            return SF_REGISTER_RCX;
    }
}

sf_size_prefix sf_size_prefix_from_size(uint8_t size) {
    switch (size) {
        case 1:
            return SF_SIZE_PREFIX_BYTE;
        case 2:
            return SF_SIZE_PREFIX_WORD;
        case 4:
            return SF_SIZE_PREFIX_DWORD;
        case 8:
            return SF_SIZE_PREFIX_QWORD;

        default:
            return SF_SIZE_PREFIX_QWORD;
    }
}

sf_register sf_register_param(uint8_t index, uint8_t size) {
    static const sf_register registers[6][4] = {
        {SF_REGISTER_RDI, SF_REGISTER_EDI, SF_REGISTER_DI,  SF_REGISTER_DIL},
        {SF_REGISTER_RSI, SF_REGISTER_ESI, SF_REGISTER_SI,  SF_REGISTER_SIL},
        {SF_REGISTER_RDX, SF_REGISTER_EDX, SF_REGISTER_DX,  SF_REGISTER_DL },
        {SF_REGISTER_RCX, SF_REGISTER_ECX, SF_REGISTER_CX,  SF_REGISTER_CL },
        {SF_REGISTER_R8,  SF_REGISTER_R8D, SF_REGISTER_R8W, SF_REGISTER_R8B},
        {SF_REGISTER_R9,  SF_REGISTER_R9D, SF_REGISTER_R9W, SF_REGISTER_R9B},
    };

    if (index >= 6) {
        return SF_REGISTER_INVALID;
    }

    switch (size) {
        case 1: {
            return registers[index][3];
        }
        case 2: {
            return registers[index][2];
        }
        case 4: {
            return registers[index][1];
        }
        case 8: {
            return registers[index][0];
        }

        default: {
            return SF_REGISTER_INVALID;
        }
    }
}
