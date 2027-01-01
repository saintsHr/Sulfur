#pragma once

#include "sulfur/shared/type.h"
#include <stddef.h>

typedef struct {
    size_t id;
    sf_type_primitive type;
    const char *value;
} sf_codegen_literal_float;

typedef struct {
    size_t float_literal_count;
    size_t float_literal_capacity;
    sf_codegen_literal_float *float_literals;
} sf_codegen_literal_list;

size_t sf_codegen_literal_new_float(
    sf_codegen_literal_list *list, sf_type_primitive type, const char *value
);

void sf_codegen_literal_list_free(sf_codegen_literal_list *list);
