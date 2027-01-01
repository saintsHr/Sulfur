#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "sulfur/io/log.h"
#include "sulfur/pipeline/frontend/ast/ast.h"
#include "sulfur/pipeline/frontend/lexer/token.h"
#include "sulfur/pipeline/frontend/semantic/semantic_const.h"
#include "sulfur/shared/operation.h"
#include "sulfur/shared/type.h"

static bool literal_magnitude_int(const sf_ast_node *node, uint64_t *out_value);
static bool literal_magnitude_float(const sf_ast_node *node, double *out_value);

static bool eval_uint_binary(
    sf_operation_type op, uint64_t l, uint64_t r, uint64_t *out_value
);
static bool eval_int_binary(
    sf_operation_type op, int64_t l, int64_t r, int64_t *out_value
);
static bool eval_float_binary(
    sf_operation_type op, double l, double r, double *out_value
);

static bool eval_float_unary(const sf_ast_node_unary *un, double *out_value);

static bool eval_int_negate(const sf_ast_node_unary *un, int64_t *out_value);
static bool eval_bool_binary(sf_ast_node_binary *bin, bool *out_value);
static bool eval_relational(sf_ast_node_binary *bin, bool *out_value);

static bool compare_int(sf_operation_type op, int64_t l, int64_t r, bool *out_value);
static bool compare_uint(sf_operation_type op, uint64_t l, uint64_t r, bool *out_value);

static bool signed_fits(sf_type_primitive type, int64_t value);
static bool check_signed_overflow(
    sf_ast_node *node, sf_type_primitive resolved, const char *filename
);
static bool check_unsigned_overflow(
    sf_ast_node *node, sf_type_primitive resolved, const char *filename
);

bool sf_semantic_const_eval_uint(sf_ast_node *node, uint64_t *out_value) {
    if (node->type == SF_AST_NODE_TYPE_LITERAL) {
        return literal_magnitude_int(node, out_value);
    }

    if (node->type != SF_AST_NODE_TYPE_BINARY) {
        return false;
    }

    sf_ast_node_binary *bin = (sf_ast_node_binary *)node;
    uint64_t l, r;

    if (!sf_semantic_const_eval_uint(bin->left, &l)) {
        return false;
    }

    if (!sf_semantic_const_eval_uint(bin->right, &r)) {
        return false;
    }

    return eval_uint_binary(bin->op, l, r, out_value);
}

bool sf_semantic_const_eval_int(sf_ast_node *node, int64_t *out_value) {
    if (node->type == SF_AST_NODE_TYPE_LITERAL) {
        uint64_t magnitude;

        if (!literal_magnitude_int(node, &magnitude)) {
            return false;
        }

        if (magnitude > (uint64_t)INT64_MAX) {
            return false;
        }

        *out_value = (int64_t)magnitude;
        return true;
    }

    if (node->type == SF_AST_NODE_TYPE_UNARY) {
        return eval_int_negate((const sf_ast_node_unary *)node, out_value);
    }

    if (node->type != SF_AST_NODE_TYPE_BINARY) {
        return false;
    }

    sf_ast_node_binary *bin = (sf_ast_node_binary *)node;
    int64_t l, r;

    if (!sf_semantic_const_eval_int(bin->left, &l)) {
        return false;
    }

    if (!sf_semantic_const_eval_int(bin->right, &r)) {
        return false;
    }

    return eval_int_binary(bin->op, l, r, out_value);
}

bool sf_semantic_const_eval_float(sf_ast_node *node, double *out_value) {
    if (node->type == SF_AST_NODE_TYPE_LITERAL) {
        double magnitude;

        if (!literal_magnitude_float(node, &magnitude)) {
            return false;
        }

        *out_value = magnitude;
        return true;
    }

    if (node->type == SF_AST_NODE_TYPE_UNARY) {
        return eval_float_unary((const sf_ast_node_unary *)node, out_value);
    }

    if (node->type != SF_AST_NODE_TYPE_BINARY) {
        return false;
    }

    sf_ast_node_binary *bin = (sf_ast_node_binary *)node;
    double l, r;

    if (!sf_semantic_const_eval_float(bin->left, &l)) {
        return false;
    }

    if (!sf_semantic_const_eval_float(bin->right, &r)) {
        return false;
    }

    return eval_float_binary(bin->op, l, r, out_value);
}

bool sf_semantic_const_eval_bool(sf_ast_node *node, bool *out_value) {
    if (node->type == SF_AST_NODE_TYPE_LITERAL) {
        sf_ast_node_literal *lit = (sf_ast_node_literal *)node;

        if (lit->token_type == SF_TOKEN_TYPE_KW_TRUE) {
            *out_value = true;
            return true;
        }

        if (lit->token_type == SF_TOKEN_TYPE_KW_FALSE) {
            *out_value = false;
            return true;
        }

        return false;
    }

    if (node->type == SF_AST_NODE_TYPE_UNARY) {
        sf_ast_node_unary *un = (sf_ast_node_unary *)node;

        if (un->op != SF_OPERATION_TYPE_LOGICAL_NOT) {
            return false;
        }

        bool operand_value;

        if (!sf_semantic_const_eval_bool(un->operand, &operand_value)) {
            return false;
        }

        *out_value = !operand_value;
        return true;
    }

    if (node->type == SF_AST_NODE_TYPE_BINARY) {
        return eval_bool_binary((sf_ast_node_binary *)node, out_value);
    }

    return false;
}

bool sf_semantic_const_check_overflow(
    sf_ast_node *node, sf_type_primitive resolved, const char *filename
) {
    if (sf_type_primitive_is_signed(resolved)) {
        return check_signed_overflow(node, resolved, filename);
    } else {
        return check_unsigned_overflow(node, resolved, filename);
    }
}

bool sf_semantic_const_is_zero(sf_ast_node *node, bool is_signed, bool is_float) {
    if (is_float) {
        double value;
        return sf_semantic_const_eval_float(node, &value) && value == 0;
    }

    if (is_signed) {
        int64_t value;
        return sf_semantic_const_eval_int(node, &value) && value == 0;
    }

    uint64_t value;
    return sf_semantic_const_eval_uint(node, &value) && value == 0;
}

void sf_semantic_const_warn(sf_semantic *s, sf_ast_node *node, const char *desc) {
    bool value;

    if (!sf_semantic_const_eval_bool(node, &value)) {
        return;
    }

    sf_log(
        "Constant Condition", desc, "Check the operands and operators.", s->filename,
        SF_LOG_CODE_SEMANTIC_CONSTANT_EXPR, node->span, SF_LOG_SEVERITY_WARNING,
        value ? "true" : "false"
    );
}

static bool literal_magnitude_int(const sf_ast_node *node, uint64_t *out_value) {
    if (node->type != SF_AST_NODE_TYPE_LITERAL) {
        return false;
    }

    const sf_ast_node_literal *lit = (const sf_ast_node_literal *)node;

    if (lit->token_type != SF_TOKEN_TYPE_LIT_INTEGER) {
        return false;
    }

    errno = 0;
    uint64_t value = strtoull(lit->value, NULL, 10);

    if (errno == ERANGE) {
        return false;
    }

    *out_value = value;
    return true;
}

static bool literal_magnitude_float(const sf_ast_node *node, double *out_value) {
    if (node->type != SF_AST_NODE_TYPE_LITERAL) {
        return false;
    }

    const sf_ast_node_literal *lit = (const sf_ast_node_literal *)node;

    if (lit->token_type != SF_TOKEN_TYPE_LIT_FLOAT) {
        return false;
    }

    errno = 0;
    double value = strtod(lit->value, NULL);

    if (errno == ERANGE || !isfinite(value)) {
        return false;
    }

    *out_value = value;
    return true;
}

static bool eval_uint_binary(
    sf_operation_type op, uint64_t l, uint64_t r, uint64_t *out_value
) {
    switch (op) {
        case SF_OPERATION_TYPE_ADD: {
            if (r > UINT64_MAX - l) {
                return false;
            }

            *out_value = l + r;
            return true;
        }
        case SF_OPERATION_TYPE_SUB: {
            if (l < r) {
                return false;
            }

            *out_value = l - r;
            return true;
        }
        case SF_OPERATION_TYPE_MUL: {
            if (l != 0 && r > UINT64_MAX / l) {
                return false;
            }

            *out_value = l * r;
            return true;
        }
        case SF_OPERATION_TYPE_DIV: {
            if (r == 0) {
                return false;
            }

            *out_value = l / r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_LSHIFT: {
            if (r >= 64) {
                return false;
            }

            *out_value = l << r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_RSHIFT: {
            if (r >= 64) {
                return false;
            }

            *out_value = l >> r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_AND: {
            *out_value = l & r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_OR: {
            *out_value = l | r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_XOR: {
            *out_value = l ^ r;
            return true;
        }
        default: {
            return false;
        }
    }
}

static bool eval_int_binary(
    sf_operation_type op, int64_t l, int64_t r, int64_t *out_value
) {
    switch (op) {
        case SF_OPERATION_TYPE_ADD: {
            if (r > 0 && l > INT64_MAX - r) {
                return false;
            }

            if (r < 0 && l < INT64_MIN - r) {
                return false;
            }

            *out_value = l + r;
            return true;
        }
        case SF_OPERATION_TYPE_SUB: {
            if (r < 0 && l > INT64_MAX + r) {
                return false;
            }

            if (r > 0 && l < INT64_MIN + r) {
                return false;
            }

            *out_value = l - r;
            return true;
        }
        case SF_OPERATION_TYPE_MUL: {
            int64_t result;

            if (__builtin_mul_overflow(l, r, &result)) {
                return false;
            }

            *out_value = result;
            return true;
        }
        case SF_OPERATION_TYPE_DIV: {
            if (r == 0) {
                return false;
            }

            if (l == INT64_MIN && r == -1) {
                return false;
            }

            *out_value = l / r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_LSHIFT: {
            if (r < 0 || r >= 64) {
                return false;
            }

            *out_value = (int64_t)((uint64_t)l << r);
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_RSHIFT: {
            if (r < 0 || r >= 64) {
                return false;
            }

            *out_value = l >> r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_AND: {
            *out_value = l & r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_OR: {
            *out_value = l | r;
            return true;
        }
        case SF_OPERATION_TYPE_BITWISE_XOR: {
            *out_value = l ^ r;
            return true;
        }
        default: {
            return false;
        }
    }
}

static bool eval_float_binary(
    sf_operation_type op, double l, double r, double *out_value
) {
    double result;

    switch (op) {
        case SF_OPERATION_TYPE_ADD:
            result = l + r;
            break;

        case SF_OPERATION_TYPE_SUB:
            result = l - r;
            break;

        case SF_OPERATION_TYPE_MUL:
            result = l * r;
            break;

        case SF_OPERATION_TYPE_DIV:
            if (r == 0.0) {
                return false;
            }

            result = l / r;
            break;

        default:
            return false;
    }

    if (!isfinite(result)) {
        return false;
    }

    *out_value = result;
    return true;
}

static bool eval_float_unary(const sf_ast_node_unary *un, double *out_value) {
    if (un->op != SF_OPERATION_TYPE_NEGATE) {
        return false;
    }

    double value;

    if (!sf_semantic_const_eval_float(un->operand, &value)) {
        return false;
    }

    value = -value;

    if (!isfinite(value)) {
        return false;
    }

    *out_value = value;
    return true;
}

static bool eval_int_negate(const sf_ast_node_unary *un, int64_t *out_value) {
    if (un->op != SF_OPERATION_TYPE_NEGATE) {
        return false;
    }

    if (un->operand->type == SF_AST_NODE_TYPE_LITERAL) {
        uint64_t magnitude;

        if (!literal_magnitude_int(un->operand, &magnitude)) {
            return false;
        }

        if (magnitude > (uint64_t)INT64_MAX + 1) {
            return false;
        }

        if (magnitude == (uint64_t)INT64_MAX + 1) {
            *out_value = INT64_MIN;
        } else {
            *out_value = -(int64_t)magnitude;
        }

        return true;
    }

    int64_t child;

    if (!sf_semantic_const_eval_int(un->operand, &child)) {
        return false;
    }

    if (child == INT64_MIN) {
        return false;
    }

    *out_value = -child;
    return true;
}

static bool eval_bool_binary(sf_ast_node_binary *bin, bool *out_value) {
    if (sf_operation_is_logical(bin->op)) {
        bool l, r;

        if (!sf_semantic_const_eval_bool(bin->left, &l)) {
            return false;
        }

        if (!sf_semantic_const_eval_bool(bin->right, &r)) {
            return false;
        }

        *out_value = (bin->op == SF_OPERATION_TYPE_LOGICAL_AND) ? (l && r) : (l || r);

        return true;
    }

    if (sf_operation_is_relational(bin->op)) {
        return eval_relational(bin, out_value);
    }

    return false;
}

static bool eval_relational(sf_ast_node_binary *bin, bool *out_value) {
    sf_type_primitive type = bin->left->resolved;

    if (type == SF_TYPE_PRIMITIVE_BOOL) {
        if (bin->op != SF_OPERATION_TYPE_RELATIONAL_EQUAL &&
            bin->op != SF_OPERATION_TYPE_RELATIONAL_NOT_EQUAL) {
            return false;
        }

        bool l, r;

        if (!sf_semantic_const_eval_bool(bin->left, &l)) {
            return false;
        }

        if (!sf_semantic_const_eval_bool(bin->right, &r)) {
            return false;
        }

        *out_value =
            (bin->op == SF_OPERATION_TYPE_RELATIONAL_EQUAL) ? (l == r) : (l != r);

        return true;
    }

    if (sf_type_primitive_is_signed(type)) {
        int64_t l, r;

        if (!sf_semantic_const_eval_int(bin->left, &l)) {
            return false;
        }

        if (!sf_semantic_const_eval_int(bin->right, &r)) {
            return false;
        }

        return compare_int(bin->op, l, r, out_value);
    }

    if (sf_type_primitive_is_float(type)) {
        double l, r;

        if (!sf_semantic_const_eval_float(bin->left, &l)) {
            return false;
        }

        if (!sf_semantic_const_eval_float(bin->right, &r)) {
            return false;
        }

        switch (bin->op) {
            case SF_OPERATION_TYPE_RELATIONAL_EQUAL:
                *out_value = l == r;
                return true;

            case SF_OPERATION_TYPE_RELATIONAL_NOT_EQUAL:
                *out_value = l != r;
                return true;

            case SF_OPERATION_TYPE_RELATIONAL_LESS:
                *out_value = l < r;
                return true;

            case SF_OPERATION_TYPE_RELATIONAL_LESS_EQUAL:
                *out_value = l <= r;
                return true;

            case SF_OPERATION_TYPE_RELATIONAL_GREATER:
                *out_value = l > r;
                return true;

            case SF_OPERATION_TYPE_RELATIONAL_GREATER_EQUAL:
                *out_value = l >= r;
                return true;

            default:
                return false;
        }
    }

    uint64_t l, r;

    if (!sf_semantic_const_eval_uint(bin->left, &l)) {
        return false;
    }

    if (!sf_semantic_const_eval_uint(bin->right, &r)) {
        return false;
    }

    return compare_uint(bin->op, l, r, out_value);
}

static bool compare_int(sf_operation_type op, int64_t l, int64_t r, bool *out_value) {
    switch (op) {
        case SF_OPERATION_TYPE_RELATIONAL_EQUAL: {
            *out_value = l == r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_NOT_EQUAL: {
            *out_value = l != r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_LESS: {
            *out_value = l < r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_LESS_EQUAL: {
            *out_value = l <= r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_GREATER: {
            *out_value = l > r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_GREATER_EQUAL: {
            *out_value = l >= r;
            return true;
        }
        default: {
            return false;
        }
    }
}

static bool compare_uint(sf_operation_type op, uint64_t l, uint64_t r, bool *out_value) {
    switch (op) {
        case SF_OPERATION_TYPE_RELATIONAL_EQUAL: {
            *out_value = l == r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_NOT_EQUAL: {
            *out_value = l != r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_LESS: {
            *out_value = l < r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_LESS_EQUAL: {
            *out_value = l <= r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_GREATER: {
            *out_value = l > r;
            return true;
        }
        case SF_OPERATION_TYPE_RELATIONAL_GREATER_EQUAL: {
            *out_value = l >= r;
            return true;
        }
        default: {
            return false;
        }
    }
}

static bool signed_fits(sf_type_primitive type, int64_t value) {
    switch (type) {
        case SF_TYPE_PRIMITIVE_I8: {
            return value >= INT8_MIN && value <= INT8_MAX;
        }
        case SF_TYPE_PRIMITIVE_I16: {
            return value >= INT16_MIN && value <= INT16_MAX;
        }
        case SF_TYPE_PRIMITIVE_I32: {
            return value >= INT32_MIN && value <= INT32_MAX;
        }
        default: {
            return true;
        }
    }
}

static bool check_signed_overflow(
    sf_ast_node *node, sf_type_primitive resolved, const char *filename
) {
    int64_t value;

    if (!sf_semantic_const_eval_int(node, &value)) {
        return true;
    }

    if (signed_fits(resolved, value)) {
        return true;
    }

    sf_log(
        "Constant Expression Overflow",
        "The constant expression evaluates to '%lld', which does not fit in "
        "type '%s'.",
        "The expression overflows at compile time; use a wider type or "
        "restructure the expression.",
        filename, SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, node->span,
        SF_LOG_SEVERITY_ERROR, (long long)value, sf_type_primitive_name[resolved]
    );

    return false;
}

static bool check_unsigned_overflow(
    sf_ast_node *node, sf_type_primitive resolved, const char *filename
) {
    uint64_t value;

    if (!sf_semantic_const_eval_uint(node, &value)) {
        if (node->type != SF_AST_NODE_TYPE_BINARY) {
            return true;
        }

        sf_ast_node_binary *bin = (sf_ast_node_binary *)node;

        if (bin->op != SF_OPERATION_TYPE_SUB) {
            return true;
        }

        uint64_t l, r;

        if (sf_semantic_const_eval_uint(bin->left, &l) &&
            sf_semantic_const_eval_uint(bin->right, &r) && l < r) {
            sf_log(
                "Constant Expression Underflow",
                "The constant expression '%llu - %llu' underflows for an "
                "unsigned type.",
                "Unsigned subtraction cannot produce a negative result, check "
                "operand order or use a signed type.",
                filename, SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, node->span,
                SF_LOG_SEVERITY_ERROR, (unsigned long long)l, (unsigned long long)r
            );

            return false;
        }

        return true;
    }

    if (sf_type_primitive_unsigned_literal_fits(resolved, value)) {
        return true;
    }

    sf_log(
        "Constant Expression Overflow",
        "The constant expression evaluates to '%llu', which does not fit in "
        "Type '%s'.",
        "The expression overflows at compile time; use a wider type or "
        "Restructure the expression.",
        filename, SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, node->span,
        SF_LOG_SEVERITY_ERROR, (unsigned long long)value, sf_type_primitive_name[resolved]
    );

    return false;
}
