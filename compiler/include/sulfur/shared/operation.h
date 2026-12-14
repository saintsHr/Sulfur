#pragma once

#include "sulfur/pipeline/midend/ir/ir.h"
#include <stdbool.h>

typedef enum sf_operation_type {
    SF_OPERATION_TYPE_UNRESOLVED,
    SF_OPERATION_TYPE_ADD,
    SF_OPERATION_TYPE_SUB,
    SF_OPERATION_TYPE_DIV,
    SF_OPERATION_TYPE_MUL,
    SF_OPERATION_TYPE_NEGATE,
    SF_OPERATION_TYPE_BITWISE_AND,
    SF_OPERATION_TYPE_BITWISE_OR,
    SF_OPERATION_TYPE_BITWISE_XOR,
    SF_OPERATION_TYPE_BITWISE_NOT,
    SF_OPERATION_TYPE_BITWISE_RSHIFT,
    SF_OPERATION_TYPE_BITWISE_LSHIFT,
    SF_OPERATION_TYPE_RELATIONAL_EQUAL,
    SF_OPERATION_TYPE_RELATIONAL_NOT_EQUAL,
    SF_OPERATION_TYPE_RELATIONAL_LESS,
    SF_OPERATION_TYPE_RELATIONAL_LESS_EQUAL,
    SF_OPERATION_TYPE_RELATIONAL_GREATER,
    SF_OPERATION_TYPE_RELATIONAL_GREATER_EQUAL,
    SF_OPERATION_TYPE_LOGICAL_OR,
    SF_OPERATION_TYPE_LOGICAL_AND,
    SF_OPERATION_TYPE_LOGICAL_NOT,
    SF_OPERATION_TYPE_PREFIX_INCREMENT,
    SF_OPERATION_TYPE_POSTFIX_INCREMENT,
    SF_OPERATION_TYPE_PREFIX_DECREMENT,
    SF_OPERATION_TYPE_POSTFIX_DECREMENT
} sf_operation_type;

const char *sf_operation_name(sf_operation_type op);
sf_ir_opcode sf_operation_to_opcode(sf_operation_type type);
bool sf_operation_is_increment_or_decrement(sf_operation_type op);
bool sf_operation_is_bitwise(sf_operation_type op);
bool sf_operation_is_logical(sf_operation_type op);
bool sf_operation_is_shift(sf_operation_type op);
bool sf_operation_is_relational(sf_operation_type op);
