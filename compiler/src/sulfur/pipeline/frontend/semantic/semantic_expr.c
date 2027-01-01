#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sulfur/io/log.h"
#include "sulfur/pipeline/frontend/ast/ast.h"
#include "sulfur/pipeline/frontend/lexer/token.h"
#include "sulfur/pipeline/frontend/semantic/semantic_const.h"
#include "sulfur/pipeline/frontend/semantic/semantic_expr.h"
#include "sulfur/pipeline/frontend/semantic/semantic_internal.h"
#include "sulfur/pipeline/frontend/semantic/symbol.h"
#include "sulfur/shared/operation.h"
#include "sulfur/shared/type.h"

static bool analyze_binary(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive expected
);
static bool analyze_binary_operands(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive operand_expected
);
static bool analyze_logical(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
);
static bool analyze_shift(sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype);
static bool analyze_relational(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
);
static bool analyze_arithmetic(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
);

static bool analyze_unary(sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected);
static bool analyze_negate(sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected);
static bool analyze_negated_literal(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
);
static bool analyze_bitwise_not(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
);
static bool analyze_increment(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
);
static bool analyze_logical_not(sf_semantic *s, sf_ast_node_unary *un);

static bool analyze_cast(sf_semantic *s, sf_ast_node_cast *cast);
static bool analyze_literal(
    sf_semantic *s, sf_ast_node_literal *lit, sf_type_primitive expected
);
static bool analyze_identifier(sf_semantic *s, sf_ast_node_identifier *id);
static bool analyze_func_call(sf_semantic *s, sf_ast_node_func_call *call);
static bool analyze_bitwise(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
);

static bool check_argument_type(
    sf_type_primitive resolved, sf_type_primitive param_type, const char *func_name, size_t index,
    sf_span span, const char *filename
);

bool sf_semantic_run_expr(sf_semantic *s, sf_ast_node *node, sf_type_primitive expected) {
    switch (node->type) {
        case SF_AST_NODE_TYPE_BINARY: {
            return analyze_binary(s, (sf_ast_node_binary *)node, expected);
        }
        case SF_AST_NODE_TYPE_UNARY: {
            return analyze_unary(s, (sf_ast_node_unary *)node, expected);
        }
        case SF_AST_NODE_TYPE_CAST: {
            return analyze_cast(s, (sf_ast_node_cast *)node);
        }
        case SF_AST_NODE_TYPE_LITERAL: {
            return analyze_literal(s, (sf_ast_node_literal *)node, expected);
        }
        case SF_AST_NODE_TYPE_IDENTIFIER: {
            return analyze_identifier(s, (sf_ast_node_identifier *)node);
        }
        case SF_AST_NODE_TYPE_FUNC_CALL: {
            return analyze_func_call(s, (sf_ast_node_func_call *)node);
        }
        default: {
            return true;
        }
    }
}

static bool analyze_binary(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive expected
) {
    sf_type_primitive operand_expected = expected;

    if (sf_operation_is_logical(bin->op)) {
        operand_expected = SF_TYPE_PRIMITIVE_BOOL;
    } else if (sf_operation_is_relational(bin->op)) {
        operand_expected = SF_TYPE_PRIMITIVE_UNRESOLVED;
    } else if (
        !sf_type_primitive_is_integer(operand_expected) &&
        !sf_type_primitive_is_float(operand_expected)
    ) {
        operand_expected = SF_TYPE_PRIMITIVE_UNRESOLVED;
    }

    if (!analyze_binary_operands(s, bin, operand_expected)) {
        return false;
    }

    sf_type_primitive ltype = bin->left->resolved;
    sf_type_primitive rtype = bin->right->resolved;

    if (ltype == SF_TYPE_PRIMITIVE_UNRESOLVED || rtype == SF_TYPE_PRIMITIVE_UNRESOLVED) {
        return false;
    }

    if (sf_operation_is_logical(bin->op)) {
        return analyze_logical(s, bin, ltype, rtype);
    }

    if (sf_operation_is_bitwise(bin->op)) {
        return analyze_bitwise(s, bin, ltype, rtype);
    }

    if (sf_operation_is_shift(bin->op)) {
        return analyze_shift(s, bin, ltype);
    }

    if (sf_operation_is_relational(bin->op)) {
        return analyze_relational(s, bin, ltype, rtype);
    }

    return analyze_arithmetic(s, bin, ltype, rtype);
}

static bool analyze_binary_operands(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive operand_expected
) {
    bool is_relational = sf_operation_is_relational(bin->op);
    bool is_shift = sf_operation_is_shift(bin->op);

    bool left_is_literal = bin->left->type == SF_AST_NODE_TYPE_LITERAL;
    bool right_is_literal = bin->right->type == SF_AST_NODE_TYPE_LITERAL;

    bool swap_order = is_relational && left_is_literal && !right_is_literal;

    if (swap_order) {
        if (!sf_semantic_run_expr(s, bin->right, operand_expected)) {
            return false;
        }

        sf_type_primitive left_expected = operand_expected;

        if (bin->right->resolved != SF_TYPE_PRIMITIVE_UNRESOLVED) {
            left_expected = bin->right->resolved;
        }

        return sf_semantic_run_expr(s, bin->left, left_expected);
    }

    if (!sf_semantic_run_expr(s, bin->left, operand_expected)) {
        return false;
    }

    sf_type_primitive right_expected = operand_expected;

    if (!is_shift && bin->left->resolved != SF_TYPE_PRIMITIVE_UNRESOLVED) {
        right_expected = bin->left->resolved;
    }

    return sf_semantic_run_expr(s, bin->right, right_expected);
}

static bool analyze_logical(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
) {
    if (ltype != SF_TYPE_PRIMITIVE_BOOL || rtype != SF_TYPE_PRIMITIVE_BOOL) {
        sf_log(
            "Type Mismatch", "Cannot perform a logical operation between '%s' and '%s'.",
            "Only use bool type literals/identifiers on logical operations.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    bin->base.resolved = SF_TYPE_PRIMITIVE_BOOL;

    sf_semantic_const_warn(
        s, &bin->base, "This logical expression always evaluates to '%s'."
    );

    return true;
}

static bool analyze_shift(sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype) {
    bin->base.resolved = ltype;

    if (!sf_type_primitive_is_integer(ltype)) {
        sf_log(
            "Invalid Operand",
            "Shift operator '%s' requires an integer operand, got '%s'.",
            "Use an integer operand for shift operations.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_operation_name(bin->op), sf_type_primitive_name[ltype]
        );

        return false;
    }

    int64_t width = sf_type_primitive_width_bits(ltype);
    int64_t shift_amount;

    if (!sf_semantic_const_eval_int(bin->right, &shift_amount)) {
        return true;
    }

    if (!sf_type_primitive_is_integer(bin->right->resolved)) {
        sf_log(
            "Invalid Operand", "Shift amount must be an integer, got '%s'.",
            "Use an integer shift amount.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[bin->right->resolved]
        );

        return false;
    }

    if (shift_amount < 0 || shift_amount >= width) {
        sf_log(
            "Shift Amount out of Range",
            "Shift amount '%lld' is out of range for type '%s' (width %lld).",
            "Use a shift amount between 0 and the type's bit width minus one.",
            s->filename, SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, bin->base.span,
            SF_LOG_SEVERITY_ERROR, (long long)shift_amount, sf_type_primitive_name[ltype],
            (long long)width
        );

        return false;
    }

    return true;
}

static bool analyze_relational(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
) {
    if (!sf_type_primitive_is_same_group(ltype, rtype)) {
        sf_log(
            "Type Mismatch", "Cannot compare '%s' and '%s'.",
            "Cast one of the operands to match the other's type.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    if (sf_type_primitive_width_bits(ltype) != sf_type_primitive_width_bits(rtype)) {
        sf_log(
            "Type Mismatch", "Cannot compare '%s' and '%s' due to differing widths.",
            "Cast one of the operands to match the other's width.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    bin->base.resolved = SF_TYPE_PRIMITIVE_BOOL;

    sf_semantic_const_warn(s, &bin->base, "This comparison always evaluates to '%s'.");

    return true;
}

static bool analyze_arithmetic(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
) {
    if (!sf_type_primitive_is_same_group(ltype, rtype)) {
        sf_log(
            "Type Mismatch", "Cannot mix '%s' and '%s' in the same expression.",
            "Cast one of the operands to match the other's type.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    if (!sf_type_primitive_is_integer(ltype) && !sf_type_primitive_is_float(ltype)) {
        sf_log(
            "Invalid Operand", "Operator '%s' requires numeric operands, got '%s'.",
            "Use a numeric operands instead.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_operation_name(bin->op), sf_type_primitive_name[ltype]
        );

        return false;
    }

    bin->base.resolved = sf_type_primitive_promote(ltype, rtype);

    if (bin->op == SF_OPERATION_TYPE_DIV &&
        sf_semantic_const_is_zero(
            bin->right, sf_type_primitive_is_signed(bin->base.resolved),
            sf_type_primitive_is_float(bin->base.resolved)
        )) {
        sf_log(
            "Division by Zero", "Constant expression divides by zero.",
            "Ensure the divisor is non-zero.", s->filename,
            SF_LOG_CODE_SEMANTIC_DIVISION_BY_ZERO, bin->base.span, SF_LOG_SEVERITY_ERROR
        );

        return false;
    }

    return sf_semantic_const_check_overflow(&bin->base, bin->base.resolved, s->filename);
}

static bool analyze_unary(sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected) {
    switch (un->op) {
        case SF_OPERATION_TYPE_NEGATE: {
            return analyze_negate(s, un, expected);
        }
        case SF_OPERATION_TYPE_BITWISE_NOT: {
            return analyze_bitwise_not(s, un, expected);
        }
        case SF_OPERATION_TYPE_POSTFIX_DECREMENT:
        case SF_OPERATION_TYPE_POSTFIX_INCREMENT:
        case SF_OPERATION_TYPE_PREFIX_DECREMENT:
        case SF_OPERATION_TYPE_PREFIX_INCREMENT: {
            return analyze_increment(s, un, expected);
        }
        case SF_OPERATION_TYPE_LOGICAL_NOT: {
            return analyze_logical_not(s, un);
        }
        default: {
            return false;
        }
    }
}

static bool analyze_negate(sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected) {
    sf_ast_node *operand = un->operand;

    if (operand->type == SF_AST_NODE_TYPE_LITERAL &&
        ((sf_ast_node_literal *)operand)->token_type == SF_TOKEN_TYPE_LIT_INTEGER) {
        return analyze_negated_literal(s, un, expected);
    }

    sf_type_primitive pass_down = expected;

    if (!sf_type_primitive_is_signed(expected) && !sf_type_primitive_is_float(expected)) {
        pass_down = SF_TYPE_PRIMITIVE_I64;
    }

    if (!sf_semantic_run_expr(s, operand, pass_down)) {
        return false;
    }

    sf_type_primitive child_type = operand->resolved;

    if (child_type == SF_TYPE_PRIMITIVE_UNRESOLVED) {
        return false;
    }

    if (!sf_type_primitive_is_signed(child_type) && !sf_type_primitive_is_float(child_type)) {
        sf_log(
            "Invalid Operand",
            "Operator '-' requires a signed numeric operand, got '%s'.",
            "Use a signed integer or floating-point operand instead.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, un->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[child_type]
        );

        return false;
    }

    un->base.resolved = child_type;

    return true;
}

static bool analyze_negated_literal(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
) {
    sf_ast_node_literal *lit = (sf_ast_node_literal *)un->operand;
    sf_type_primitive target = expected;

    if (target != SF_TYPE_PRIMITIVE_UNRESOLVED && sf_type_primitive_is_integer(target) &&
        !sf_type_primitive_is_signed(target)) {
        sf_log(
            "Negative Literal in Unsigned Context",
            "Cannot assign a negative literal to a variable of unsigned type "
            "'%s'.",
            "Use a signed type, or remove the negation.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, un->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[target]
        );

        return false;
    }

    if (target == SF_TYPE_PRIMITIVE_UNRESOLVED || !sf_type_primitive_is_integer(target) ||
        !sf_type_primitive_is_signed(target)) {
        target = SF_TYPE_PRIMITIVE_I64;
    }

    errno = 0;
    uint64_t magnitude = strtoull(lit->value, NULL, 10);

    if (errno == ERANGE || !sf_type_primitive_signed_literal_fits_negated(target, magnitude)) {
        sf_log(
            "Integer Literal out of Range", "Literal '-%s' does not fit in type '%s'.",
            "Use a wider type, or cast explicitly if truncation is intended.",
            s->filename, SF_LOG_CODE_SEMANTIC_INVALID_LITERAL, un->base.span,
            SF_LOG_SEVERITY_ERROR, lit->value, sf_type_primitive_name[target]
        );

        return false;
    }

    lit->base.resolved = target;
    un->base.resolved = target;

    return true;
}

static bool analyze_bitwise_not(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
) {
    if (!sf_semantic_run_expr(s, un->operand, expected)) {
        return false;
    }

    sf_type_primitive child_type = un->operand->resolved;

    if (!sf_type_primitive_is_integer(child_type)) {
        sf_log(
            "Invalid Operand", "Operator '~' requires an integer operand, got '%s'.",
            "Use a integer operand instead.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, un->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[child_type]
        );

        return false;
    }

    un->base.resolved = child_type;

    return true;
}

static bool analyze_increment(
    sf_semantic *s, sf_ast_node_unary *un, sf_type_primitive expected
) {
    if (un->operand->type != SF_AST_NODE_TYPE_IDENTIFIER) {
        sf_log(
            "Invalid Operand", "Operand of '++'/'--' must be a lvalue.",
            "Only lvalues can be incremented or decremented.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, un->base.span, SF_LOG_SEVERITY_ERROR
        );

        return false;
    }

    if (!sf_semantic_run_expr(s, un->operand, expected)) {
        return false;
    }

    sf_type_primitive child_type = un->operand->resolved;

    if (!sf_type_primitive_is_integer(child_type) && !sf_type_primitive_is_float(child_type)) {
        sf_log(
            "Invalid Operand",
            "Operator '++'/'--' requires an numeric operand, got '%s'.",
            "Use a integer numeric instead.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, un->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[child_type]
        );

        return false;
    }

    sf_ast_node_identifier *id = (sf_ast_node_identifier *)un->operand;

    if (id->sym->qualifiers.is_mutable == false) {
        sf_log(
            "Invalid Assign", "Cannot increment or decrement an immutable variable.",
            "Make the variable mutable or dont assign to it.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_ASSIGN, un->base.span, SF_LOG_SEVERITY_ERROR
        );

        return false;
    }

    un->base.resolved = child_type;

    return true;
}

static bool analyze_logical_not(sf_semantic *s, sf_ast_node_unary *un) {
    if (!sf_semantic_run_expr(s, un->operand, SF_TYPE_PRIMITIVE_BOOL)) {
        return false;
    }

    if (un->operand->resolved != SF_TYPE_PRIMITIVE_BOOL) {
        sf_log(
            "Invalid Operand", "Operator '!' requires a boolean operand, got '%s'.",
            "Use a boolean operand instead.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, un->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[un->operand->resolved]
        );

        return false;
    }

    sf_semantic_const_warn(s, &un->base, "This expression always evaluates to '%s'.");

    un->base.resolved = SF_TYPE_PRIMITIVE_BOOL;

    return true;
}

static bool analyze_cast(sf_semantic *s, sf_ast_node_cast *cast) {
    if (!sf_semantic_run_expr(s, cast->operand, SF_TYPE_PRIMITIVE_UNRESOLVED)) {
        return false;
    }

    sf_type_primitive from_type = cast->operand->resolved;
    sf_type_primitive to_type = cast->target_type;

    if (from_type == SF_TYPE_PRIMITIVE_UNRESOLVED) {
        return false;
    }

    if (from_type == to_type) {
        sf_log(
            "Useless Cast", "The expression already has type '%s'.", "Remove the cast.",
            s->filename, SF_LOG_CODE_SEMANTIC_USELESS_CAST, cast->base.span,
            SF_LOG_SEVERITY_WARNING, sf_type_primitive_name[to_type]
        );
    }

    if (!sf_type_primitive_is_castable(from_type, to_type)) {
        sf_log(
            "Invalid Cast", "Cannot cast '%s' to '%s'.",
            "These types are not compatible for casting.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_EXPLICIT_CAST, cast->base.span,
            SF_LOG_SEVERITY_ERROR, sf_type_primitive_name[from_type],
            sf_type_primitive_name[to_type]
        );

        return false;
    }

    cast->base.resolved = to_type;

    return true;
}

static bool analyze_literal(
    sf_semantic *s, sf_ast_node_literal *lit, sf_type_primitive expected
) {
    if (lit->token_type == SF_TOKEN_TYPE_KW_TRUE ||
        lit->token_type == SF_TOKEN_TYPE_KW_FALSE) {
        lit->base.resolved = SF_TYPE_PRIMITIVE_BOOL;
        return true;
    }

    if (lit->token_type == SF_TOKEN_TYPE_CHAR) {
        lit->base.resolved = SF_TYPE_PRIMITIVE_U8;
        return true;
    }

    if (lit->token_type == SF_TOKEN_TYPE_LIT_FLOAT) {
        sf_type_primitive target = expected;

        if (target != SF_TYPE_PRIMITIVE_F32 && target != SF_TYPE_PRIMITIVE_F64) {
            target = SF_TYPE_PRIMITIVE_F64;
        }

        lit->base.resolved = target;
        return true;
    }

    if (lit->token_type != SF_TOKEN_TYPE_LIT_INTEGER) {
        return true;
    }

    sf_type_primitive target = expected;

    if (target == SF_TYPE_PRIMITIVE_UNRESOLVED || !sf_type_primitive_is_integer(target)) {
        target = SF_TYPE_PRIMITIVE_I64;
    }

    errno = 0;
    uint64_t raw = strtoull(lit->value, NULL, 10);

    if (errno == ERANGE) {
        sf_log(
            "Integer Literal out of Range", "Literal '%s' is too large to represent.",
            "This value does not fit in any integer type.", s->filename,
            SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, lit->base.span, SF_LOG_SEVERITY_ERROR,
            lit->value
        );

        return false;
    }

    if (!sf_type_primitive_unsigned_literal_fits(target, raw)) {
        sf_log(
            "Integer Literal out of Range", "Literal '%s' does not fit in type '%s'.",
            "Use a wider type, or cast explicitly if truncation is intended.",
            s->filename, SF_LOG_CODE_SEMANTIC_LITERAL_OVERFLOW, lit->base.span,
            SF_LOG_SEVERITY_ERROR, lit->value, sf_type_primitive_name[target]
        );

        return false;
    }

    lit->base.resolved = target;

    return true;
}

static bool analyze_identifier(sf_semantic *s, sf_ast_node_identifier *id) {
    const char *name = sf_path_name(&id->path);

    if (name == NULL) {
        return false;
    }

    sf_symbol_var *sym = sf_scope_lookup(s->scope, name);

    if (sym == NULL) {
        sf_semantic_report_undeclared(s, name, id->base.span);
        return false;
    }

    if (!sym->initialized) {
        sf_log(
            "Uninitialized Variable", "'%s' may be used before being initialized.",
            "Assign a value to the variable in every path before using it.", s->filename,
            SF_LOG_CODE_SEMANTIC_UNINITIALIZED, id->base.span, SF_LOG_SEVERITY_ERROR, name
        );

        return false;
    }

    id->base.resolved = sym->type;
    id->depth = sym->depth;
    id->id = sym->id;
    id->sym = sym;

    return true;
}

static bool analyze_func_call(sf_semantic *s, sf_ast_node_func_call *call) {
    sf_ast_node_identifier *callee = (sf_ast_node_identifier *)call->callee;

    const sf_symbol_func *sym = sf_semantic_resolve_func(s, &callee->path);

    if (sym == NULL) {
        char shown[SF_NS_QNAME_MAX];

        if (!sf_namespace_format(
                shown, sizeof shown, &s->ns, 0, callee->path.segments,
                callee->path.segment_count
            )) {
            shown[0] = '\0';
        }

        const char *closest = sf_semantic_suggest_func(s, &callee->path);

        if (closest != NULL) {
            sf_log(
                "Undeclared Function", "Function '%s' is not declared until this call.",
                "Did you mean '%s'?", s->filename, SF_LOG_CODE_SEMANTIC_UNDECLARED,
                callee->base.span, SF_LOG_SEVERITY_ERROR, shown, closest
            );
        } else {
            sf_log(
                "Undeclared Function", "Function '%s' is not declared until this call.",
                "Declare the function before calling.", s->filename,
                SF_LOG_CODE_SEMANTIC_UNDECLARED, callee->base.span, SF_LOG_SEVERITY_ERROR,
                shown
            );
        }

        for (size_t i = 0; i < call->argument_count; i++) {
            sf_semantic_run_expr(s, call->arguments[i], SF_TYPE_PRIMITIVE_UNRESOLVED);
        }

        return false;
    }

    bool ok = true;

    if (strcmp(sym->link_name, SF_SEMANTIC_ENTRY_NAME) == 0) {
        sf_log(
            "Invalid Call", "Function '%s' must not be called.",
            "The entry point cannot be called directly.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_CALL, callee->base.span, SF_LOG_SEVERITY_ERROR,
            sym->name
        );

        ok = false;
    }

    for (size_t i = 0; i < call->argument_count; i++) {
        sf_type_primitive expected = SF_TYPE_PRIMITIVE_UNRESOLVED;
        bool has_param = i < sym->parameter_count;

        if (has_param) {
            expected = sym->parameters[i].type;
        }

        sf_ast_node *arg = call->arguments[i];

        if (!sf_semantic_run_expr(s, arg, expected)) {
            ok = false;
            continue;
        }

        if (has_param && !check_argument_type(
                             arg->resolved, expected, sym->name, i, arg->span, s->filename
                         )) {
            ok = false;
        } else if (
            has_param && arg->resolved != SF_TYPE_PRIMITIVE_UNRESOLVED &&
            arg->resolved != expected
        ) {
            sf_ast_node_cast *cast =
                sf_ast_node_new_cast(s->arena, arg, expected, arg->span);

            cast->base.resolved = expected;
            call->arguments[i] = (sf_ast_node *)cast;
        }
    }

    if (call->argument_count != sym->parameter_count) {
        sf_log(
            "Wrong Argument Count",
            "Function '%s' expects %zu arguments, but %zu were provided.",
            "Pass exactly the number of arguments the function declares.", s->filename,
            SF_LOG_CODE_SEMANTIC_ARGUMENT_COUNT, callee->base.span, SF_LOG_SEVERITY_ERROR,
            sym->name, sym->parameter_count, call->argument_count
        );

        ok = false;
    }

    if (ok == true) {
        call->base.resolved = sym->return_type;
        call->link_name = sym->link_name;
    }

    return ok;
}

static bool check_argument_type(
    sf_type_primitive resolved, sf_type_primitive param_type, const char *func_name, size_t index,
    sf_span span, const char *filename
) {
    if (resolved == SF_TYPE_PRIMITIVE_UNRESOLVED) {
        return true;
    }

    if (!sf_type_primitive_is_same_group(resolved, param_type)) {
        sf_log(
            "Type Mismatch",
            "Argument %zu of '%s' expects '%s', but this expression has "
            "Type '%s'.",
            "Make sure the argument matches the parameter type, or cast it.", filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, span, SF_LOG_SEVERITY_ERROR, index + 1,
            func_name, sf_type_primitive_name[param_type], sf_type_primitive_name[resolved]
        );

        return false;
    }

    if (sf_type_primitive_width_bytes(resolved) > sf_type_primitive_width_bytes(param_type)) {
        sf_log(
            "Narrowing Conversion",
            "Cannot implicitly narrow '%s' to '%s' in argument %zu of '%s'.",
            "Cast the argument explicitly, or change the parameter type.", filename,
            SF_LOG_CODE_SEMANTIC_INVALID_IMPLICIT_CAST, span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[resolved], sf_type_primitive_name[param_type], index + 1,
            func_name
        );

        return false;
    }

    return true;
}

static bool analyze_bitwise(
    sf_semantic *s, sf_ast_node_binary *bin, sf_type_primitive ltype, sf_type_primitive rtype
) {
    if (!sf_type_primitive_is_integer(ltype) || !sf_type_primitive_is_integer(rtype)) {
        sf_log(
            "Invalid Operand",
            "Bitwise operator '%s' requires integer operands, got '%s' and '%s'.",
            "Use integer operands for bitwise operations.", s->filename,
            SF_LOG_CODE_SEMANTIC_INVALID_OPERAND, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_operation_name(bin->op), sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    if (!sf_type_primitive_is_same_group(ltype, rtype)) {
        sf_log(
            "Type Mismatch", "Cannot mix '%s' and '%s' in a bitwise operation.",
            "Cast one of the operands to match the other's type.", s->filename,
            SF_LOG_CODE_SEMANTIC_TYPE_MISMATCH, bin->base.span, SF_LOG_SEVERITY_ERROR,
            sf_type_primitive_name[ltype], sf_type_primitive_name[rtype]
        );

        return false;
    }

    bin->base.resolved = sf_type_primitive_promote(ltype, rtype);

    return true;
}
