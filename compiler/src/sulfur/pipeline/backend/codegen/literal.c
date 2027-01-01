#include "sulfur/pipeline/backend/codegen/literal.h"
#include <stdlib.h>
#include <string.h>

size_t sf_codegen_literal_new_float(
    sf_codegen_literal_list *list, sf_type_primitive type, const char *value
) {
    for (size_t i = 0; i < list->float_literal_count; i++) {
        sf_codegen_literal_float *literal = &list->float_literals[i];

        if (literal->type == type && strcmp(literal->value, value) == 0) {
            return literal->id;
        }
    }

    if (list->float_literal_count >= list->float_literal_capacity) {
        size_t new_capacity =
            list->float_literal_capacity == 0 ? 8 : list->float_literal_capacity * 2;

        sf_codegen_literal_float *new_literals = realloc(
            list->float_literals, new_capacity * sizeof(sf_codegen_literal_float)
        );

        if (new_literals == NULL) {
            return SIZE_MAX;
        }

        list->float_literals = new_literals;
        list->float_literal_capacity = new_capacity;
    }

    size_t id = list->float_literal_count;

    list->float_literals[id] = (sf_codegen_literal_float){
        .id = id,
        .type = type,
        .value = value,
    };

    list->float_literal_count++;

    return id;
}

void sf_codegen_literal_list_free(sf_codegen_literal_list *list) {
    if (list->float_literals != NULL) {
        free(list->float_literals);
    }

    list->float_literals = NULL;
    list->float_literal_count = 0;
    list->float_literal_capacity = 0;
}
