#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum sf_type_primitive {
    SF_TYPE_PRIMITIVE_UNRESOLVED,

    SF_TYPE_PRIMITIVE_I8,
    SF_TYPE_PRIMITIVE_I16,
    SF_TYPE_PRIMITIVE_I32,
    SF_TYPE_PRIMITIVE_I64,

    SF_TYPE_PRIMITIVE_U8,
    SF_TYPE_PRIMITIVE_U16,
    SF_TYPE_PRIMITIVE_U32,
    SF_TYPE_PRIMITIVE_U64,

    SF_TYPE_PRIMITIVE_F32,
    SF_TYPE_PRIMITIVE_F64,

    SF_TYPE_PRIMITIVE_BOOL,
    SF_TYPE_PRIMITIVE_VOID,

    SF_TYPE_PRIMITIVE_COUNT
} sf_type_primitive;

typedef enum sf_type_class {
    SF_TYPE_CLASS_PRIMITIVE,
    SF_TYPE_CLASS_USER,
    SF_TYPE_CLASS_POINTER
} sf_type_class;

typedef struct sf_type_pointer {
    struct sf_type *pointee;
} sf_type_pointer;

typedef struct sf_type {
    sf_type_class class;
    union {
        sf_type_primitive primitive;
        sf_type_pointer pointer;
        const char *user;
    };
} sf_type;

extern const char *sf_type_primitive_name[SF_TYPE_PRIMITIVE_COUNT];

bool sf_type_primitive_unsigned_literal_fits(sf_type_primitive type, uint64_t value);
bool sf_type_primitive_signed_literal_fits_negated(sf_type_primitive type, uint64_t magnitude);

bool sf_type_primitive_is_integer(sf_type_primitive type);
bool sf_type_primitive_is_float(sf_type_primitive type);
bool sf_type_primitive_is_unsigned(sf_type_primitive type);
bool sf_type_primitive_is_signed(sf_type_primitive type);

bool sf_type_primitive_is_same_group(sf_type_primitive a, sf_type_primitive b);
bool sf_type_primitive_is_castable(sf_type_primitive from, sf_type_primitive to);

uint8_t sf_type_primitive_width_bits(sf_type_primitive type);
uint8_t sf_type_primitive_width_bytes(sf_type_primitive type);

sf_type_primitive sf_type_primitive_promote(sf_type_primitive a, sf_type_primitive b);
