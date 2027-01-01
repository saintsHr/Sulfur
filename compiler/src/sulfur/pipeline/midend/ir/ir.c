#include "sulfur/pipeline/midend/ir/ir.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sulfur/io/log.h"
#include "sulfur/pipeline/frontend/ast/ast.h"
#include "sulfur/pipeline/frontend/semantic/mangle.h"
#include "sulfur/shared/arena.h"
#include "sulfur/shared/operation.h"
#include "sulfur/shared/type.h"

static const sf_ir_operand k_no_operand = {0};

static void push(sf_arena *arena, sf_ir_context *context, sf_ir_operation operation);
static void emit(
    sf_arena *arena, sf_ir_context *context, sf_ir_opcode opcode, sf_ir_operand a,
    sf_ir_operand b, sf_ir_operand c
);

static sf_ir_context context_from_function(sf_ir_function *function);

static sf_ir_operand new_label(sf_ir_program *program);
static sf_ir_operand new_temporary(sf_ir_context *context, sf_type_primitive type);
static sf_ir_operand new_immediate(sf_type_primitive type, const char *value);

static void add_function(
    sf_arena *arena, sf_ir_program *program, sf_ir_function function
);

static void generate_statement(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program, sf_ast_node *node
);
static void generate_var_decl(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_var_decl *dcl
);
static void generate_var_assign(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_var_assign *as
);
static void generate_assignment(
    sf_arena *arena, sf_ir_context *context, sf_ir_operand dst, sf_ast_node *value
);
static void generate_block(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_block *block
);
static void generate_if(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_if *if_stmt
);
static void generate_while(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_while *while_stmt
);
static void generate_function(
    sf_arena *arena, sf_ir_program *program, sf_ast_node_func_decl *func
);
static void generate_return(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_return *ret
);

static sf_ir_operand generate_expression(
    sf_arena *arena, sf_ir_context *context, sf_ast_node *node
);
static sf_ir_operand generate_expression_into(
    sf_arena *arena, sf_ir_context *context, sf_ast_node *node, sf_ir_operand *hint
);
static sf_ir_operand generate_binary(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_binary *ex, sf_ir_operand *hint
);
static sf_ir_operand generate_unary(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_unary *un, sf_ir_operand *hint
);
static sf_ir_operand generate_increment(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_unary *un
);
static sf_ir_operand generate_cast(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_cast *cast, sf_ir_operand *hint
);
static sf_ir_operand generate_literal(sf_ast_node_literal *lt);
static sf_ir_operand generate_identifier(sf_arena *arena, sf_ast_node_identifier *id);
static sf_ir_operand generate_call(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_func_call *call,
    sf_ir_operand *hint
);
static void generate_namespace(
    sf_arena *arena, sf_ir_program *program, sf_ast_node_namespace *ns
);

static bool ends_with_return(const sf_ir_function *func);

static void print_operand(sf_ir_operand op);
static void print_operation(const sf_ir_operation *op);
static void print_operations(const sf_ir_operation *operations, size_t count);

static const char *binary_symbol(sf_ir_opcode opcode);
static const char *unary_symbol(sf_ir_opcode opcode);

static bool has_definition(const sf_ir_program *ir, const char *name);
static bool has_extern(const sf_ir_program *ir, const char *name);
static bool has_global(const sf_ir_program *ir, const char *name);

static void collect_externs(sf_arena *arena, sf_ir_program *ir);
static void collect_globals(sf_arena *arena, sf_ir_program *ir);

static void add_extern(sf_arena *arena, sf_ir_program *ir, const char *name);

sf_ir_program sf_ir_run(sf_arena *arena, const sf_ast_node_program *program) {
    sf_ir_program ir = {0};
    sf_ir_context ctx = {0};

    for (size_t i = 0; i < program->statement_count; i++) {
        generate_statement(arena, &ctx, &ir, program->statements[i]);
    }

    collect_externs(arena, &ir);
    collect_globals(arena, &ir);

    return ir;
}

void sf_ir_print(const sf_ir_program *program) {
    for (size_t f = 0; f < program->function_count; f++) {
        const sf_ir_function *func = &program->functions[f];

        printf("function %s(", func->name);

        for (size_t p = 0; p < func->parameter_count; p++) {
            print_operand((sf_ir_operand){
                .type = SF_IR_OPERAND_TYPE_VARIABLE,
                .value_type = func->parameters[p].type,
                .variable_name = func->parameters[p].name
            });

            if (p + 1 < func->parameter_count) {
                printf(", ");
            }
        }

        printf(") %s", sf_type_primitive_name[func->return_type]);
        if (func->operation_count > 0) {
            printf(":");
        }
        printf("\n");
        print_operations(func->operations, func->operation_count);
    }
}

static void push(sf_arena *arena, sf_ir_context *context, sf_ir_operation operation) {
    if (*context->operation_count >= *context->operation_capacity) {
        size_t new_capacity =
            *context->operation_capacity == 0 ? 8 : *context->operation_capacity * 2;

        sf_ir_operation *grown = sf_arena_grow_array(
            arena, *context->operations, *context->operation_count, new_capacity,
            sizeof(sf_ir_operation)
        );

        if (grown == NULL) {
            sf_log_out_of_memory("N/A");

            return;
        }

        *context->operations = grown;
        *context->operation_capacity = new_capacity;
    }

    (*context->operations)[(*context->operation_count)++] = operation;
}

static void emit(
    sf_arena *arena, sf_ir_context *context, sf_ir_opcode opcode, sf_ir_operand a,
    sf_ir_operand b, sf_ir_operand c
) {
    push(
        arena, context,
        (sf_ir_operation){
            .opcode = opcode,
            .operand1 = a,
            .operand2 = b,
            .operand3 = c,
        }
    );
}

static sf_ir_context context_from_function(sf_ir_function *function) {
    return (sf_ir_context){
        .operations = &function->operations,
        .operation_count = &function->operation_count,
        .operation_capacity = &function->operation_capacity,
        .next_temp = &function->next_temp,
    };
}

static sf_ir_operand new_temporary(sf_ir_context *context, sf_type_primitive type) {
    sf_ir_operand op = {0};
    op.type = SF_IR_OPERAND_TYPE_TEMPORARY;
    op.value_type = type;
    op.temporary_id = (*context->next_temp)++;

    return op;
}

static sf_ir_operand new_label(sf_ir_program *program) {
    sf_ir_operand op = {0};
    op.type = SF_IR_OPERAND_TYPE_LABEL;
    op.value_type = SF_TYPE_PRIMITIVE_UNRESOLVED;
    op.label_id = program->next_label++;

    return op;
}

static sf_ir_operand new_immediate(sf_type_primitive type, const char *value) {
    sf_ir_operand op = {0};
    op.type = SF_IR_OPERAND_TYPE_IMMEDIATE;
    op.value_type = type;
    op.immediate_value = value;

    return op;
}

static void add_function(
    sf_arena *arena, sf_ir_program *program, sf_ir_function function
) {
    if (program->function_count >= program->function_capacity) {
        size_t new_capacity =
            program->function_capacity == 0 ? 8 : program->function_capacity * 2;

        sf_ir_function *grown = sf_arena_grow_array(
            arena, program->functions, program->function_count, new_capacity,
            sizeof(sf_ir_function)
        );

        if (grown == NULL) {
            sf_log_out_of_memory("N/A");

            return;
        }

        program->functions = grown;
        program->function_capacity = new_capacity;
    }

    program->functions[program->function_count++] = function;
}

static void generate_statement(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program, sf_ast_node *node
) {
    if (node == NULL) {
        return;
    }

    switch (node->type) {
        case SF_AST_NODE_TYPE_VAR_DECL: {
            generate_var_decl(arena, context, (sf_ast_node_var_decl *)node);
            break;
        }
        case SF_AST_NODE_TYPE_VAR_ASSIGN: {
            generate_var_assign(arena, context, (sf_ast_node_var_assign *)node);
            break;
        }
        case SF_AST_NODE_TYPE_BLOCK: {
            generate_block(arena, context, program, (sf_ast_node_block *)node);
            break;
        }
        case SF_AST_NODE_TYPE_IF: {
            generate_if(arena, context, program, (sf_ast_node_if *)node);
            break;
        }
        case SF_AST_NODE_TYPE_WHILE: {
            generate_while(arena, context, program, (sf_ast_node_while *)node);
            break;
        }
        case SF_AST_NODE_TYPE_FUNC_DECL: {
            generate_function(arena, program, (sf_ast_node_func_decl *)node);
            break;
        }
        case SF_AST_NODE_TYPE_RETURN: {
            generate_return(arena, context, (sf_ast_node_return *)node);
            break;
        }
        case SF_AST_NODE_TYPE_NAMESPACE: {
            generate_namespace(arena, program, (sf_ast_node_namespace *)node);
            break;
        }

        default: {
            (void)generate_expression(arena, context, node);
            break;
        }
    }
}

static void generate_var_decl(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_var_decl *dcl
) {
    if (dcl->value == NULL) {
        return;
    }

    sf_ir_operand dst = {
        .type = SF_IR_OPERAND_TYPE_VARIABLE,
        .value_type = dcl->var_type,
        .variable_name = sf_mangle_variable(arena, dcl->name, dcl->id),
    };

    generate_assignment(arena, context, dst, dcl->value);
}

static void generate_var_assign(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_var_assign *as
) {
    const char *name = sf_path_name(&as->path);
    assert(name != NULL);

    sf_ir_operand dst = {
        .type = SF_IR_OPERAND_TYPE_VARIABLE,
        .value_type = as->base.resolved,
        .variable_name = sf_mangle_variable(arena, name, as->id),
    };

    generate_assignment(arena, context, dst, as->value);
}

static void generate_assignment(
    sf_arena *arena, sf_ir_context *context, sf_ir_operand dst, sf_ast_node *value
) {
    sf_ir_operand src = generate_expression_into(arena, context, value, &dst);

    bool wrote_directly = src.type == SF_IR_OPERAND_TYPE_VARIABLE &&
                          strcmp(src.variable_name, dst.variable_name) == 0;

    if (!wrote_directly) {
        emit(arena, context, SF_IR_OPCODE_ASSIGN, dst, src, k_no_operand);
    }
}

static void generate_block(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_block *block
) {
    for (size_t i = 0; i < block->statement_count; i++) {
        generate_statement(arena, context, program, block->statements[i]);
    }
}

static void generate_if(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_if *if_stmt
) {
    sf_ir_operand cond = generate_expression(arena, context, if_stmt->condition);

    sf_ir_operand else_id = new_label(program);
    sf_ir_operand end_id = k_no_operand;

    bool has_else = if_stmt->branch_else != NULL;

    if (has_else) {
        end_id = new_label(program);
    }

    emit(arena, context, SF_IR_OPCODE_JMP_COND, else_id, cond, k_no_operand);
    generate_statement(arena, context, program, if_stmt->branch_then);

    if (!has_else) {
        emit(arena, context, SF_IR_OPCODE_LABEL, else_id, k_no_operand, k_no_operand);
        return;
    }

    emit(arena, context, SF_IR_OPCODE_JMP_INCOND, end_id, k_no_operand, k_no_operand);
    emit(arena, context, SF_IR_OPCODE_LABEL, else_id, k_no_operand, k_no_operand);
    generate_statement(arena, context, program, if_stmt->branch_else);
    emit(arena, context, SF_IR_OPCODE_LABEL, end_id, k_no_operand, k_no_operand);
}

static void generate_while(
    sf_arena *arena, sf_ir_context *context, sf_ir_program *program,
    sf_ast_node_while *while_stmt
) {
    sf_ir_operand start_id = new_label(program);
    sf_ir_operand end_id = new_label(program);

    emit(arena, context, SF_IR_OPCODE_LABEL, start_id, k_no_operand, k_no_operand);

    sf_ir_operand cond = generate_expression(arena, context, while_stmt->condition);

    emit(arena, context, SF_IR_OPCODE_JMP_COND, end_id, cond, k_no_operand);
    generate_statement(arena, context, program, while_stmt->branch_do);
    emit(arena, context, SF_IR_OPCODE_JMP_INCOND, start_id, k_no_operand, k_no_operand);
    emit(arena, context, SF_IR_OPCODE_LABEL, end_id, k_no_operand, k_no_operand);
}

static void generate_function(
    sf_arena *arena, sf_ir_program *program, sf_ast_node_func_decl *func
) {
    sf_ir_function func_ir = {
        .name = (func->link_name != NULL ? func->link_name : func->name),
        .parameters = func->parameters,
        .parameter_count = func->parameter_count,
        .return_type = func->return_type,
        .operations = NULL,
        .next_temp = 0,
        .operation_capacity = 0,
        .operation_count = 0,
        .qualifiers = func->qualifiers,
        .defined = func->body != NULL
    };

    if (func->parameter_count > 0) {
        func_ir.parameters =
            sf_arena_alloc(arena, sizeof(*func_ir.parameters) * func->parameter_count);

        if (func_ir.parameters == NULL) {
            sf_log_out_of_memory("N/A");

            return;
        }

        for (size_t i = 0; i < func_ir.parameter_count; i++) {
            sf_parameter p_ast = func->parameters[i];
            sf_parameter *p_ir = &func_ir.parameters[i];

            p_ir->name = sf_mangle_variable(arena, p_ast.name, p_ast.id);
            p_ir->type = p_ast.type;
            p_ir->id = p_ast.id;
        }
    }

    if (func->body != NULL) {
        sf_ir_context ctx = context_from_function(&func_ir);

        generate_statement(arena, &ctx, program, func->body);

        if (func->return_type == SF_TYPE_PRIMITIVE_VOID && !ends_with_return(&func_ir)) {
            emit(
                arena, &ctx, SF_IR_OPCODE_RETURN, k_no_operand, k_no_operand, k_no_operand
            );
        }
    }

    add_function(arena, program, func_ir);
}

static void generate_return(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_return *ret
) {
    sf_ir_operand value = k_no_operand;

    if (ret->value != NULL) {
        value = generate_expression(arena, context, ret->value);
    }

    emit(arena, context, SF_IR_OPCODE_RETURN, value, k_no_operand, k_no_operand);
}

static sf_ir_operand generate_expression(
    sf_arena *arena, sf_ir_context *context, sf_ast_node *node
) {
    return generate_expression_into(arena, context, node, NULL);
}

static sf_ir_operand generate_expression_into(
    sf_arena *arena, sf_ir_context *context, sf_ast_node *node, sf_ir_operand *hint
) {
    if (node == NULL) {
        return k_no_operand;
    }

    switch (node->type) {
        case SF_AST_NODE_TYPE_BINARY: {
            return generate_binary(arena, context, (sf_ast_node_binary *)node, hint);
        }
        case SF_AST_NODE_TYPE_UNARY: {
            return generate_unary(arena, context, (sf_ast_node_unary *)node, hint);
        }
        case SF_AST_NODE_TYPE_CAST: {
            return generate_cast(arena, context, (sf_ast_node_cast *)node, hint);
        }
        case SF_AST_NODE_TYPE_LITERAL: {
            return generate_literal((sf_ast_node_literal *)node);
        }
        case SF_AST_NODE_TYPE_IDENTIFIER: {
            return generate_identifier(arena, (sf_ast_node_identifier *)node);
        }
        case SF_AST_NODE_TYPE_FUNC_CALL: {
            return generate_call(arena, context, (sf_ast_node_func_call *)node, hint);
        }

        default: {
            return k_no_operand;
        }
    }
}

static sf_ir_operand generate_binary(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_binary *ex, sf_ir_operand *hint
) {
    sf_ir_opcode opcode = sf_operation_to_opcode(ex->op);

    sf_ir_operand left = generate_expression(arena, context, ex->left);
    sf_ir_operand right = generate_expression(arena, context, ex->right);
    sf_ir_operand dst = hint != NULL ? *hint : new_temporary(context, ex->base.resolved);

    emit(arena, context, opcode, dst, left, right);

    return dst;
}

static sf_ir_operand generate_unary(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_unary *un, sf_ir_operand *hint
) {
    if (sf_operation_is_increment_or_decrement(un->op)) {
        return generate_increment(arena, context, un);
    }
    sf_ir_opcode opcode = sf_operation_to_opcode(un->op);

    sf_ir_operand src = generate_expression(arena, context, un->operand);
    sf_ir_operand dst = hint != NULL ? *hint : new_temporary(context, un->base.resolved);

    emit(arena, context, opcode, dst, src, k_no_operand);

    return dst;
}

static sf_ir_operand generate_increment(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_unary *un
) {
    sf_ir_operand variable = generate_expression(arena, context, un->operand);
    sf_ir_operand updated = new_temporary(context, un->base.resolved);

    sf_ir_operand one = sf_type_primitive_is_float(un->base.resolved) ?
                            new_immediate(un->base.resolved, "1.0") :
                            new_immediate(un->base.resolved, "1");

    bool is_increment = un->op == SF_OPERATION_TYPE_PREFIX_INCREMENT ||
                        un->op == SF_OPERATION_TYPE_POSTFIX_INCREMENT;

    bool is_postfix = un->op == SF_OPERATION_TYPE_POSTFIX_INCREMENT ||
                      un->op == SF_OPERATION_TYPE_POSTFIX_DECREMENT;

    sf_ir_opcode opcode = is_increment ? SF_IR_OPCODE_ADD : SF_IR_OPCODE_SUB;
    sf_ir_operand result = updated;

    if (is_postfix) {
        result = new_temporary(context, un->base.resolved);
        emit(arena, context, SF_IR_OPCODE_ASSIGN, result, variable, k_no_operand);
    }

    emit(arena, context, opcode, updated, variable, one);
    emit(arena, context, SF_IR_OPCODE_ASSIGN, variable, updated, k_no_operand);

    return result;
}

static sf_ir_operand generate_cast(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_cast *cast, sf_ir_operand *hint
) {
    sf_ir_operand src = generate_expression(arena, context, cast->operand);
    sf_ir_operand dst =
        hint != NULL ? *hint : new_temporary(context, cast->base.resolved);

    emit(arena, context, SF_IR_OPCODE_CAST, dst, src, k_no_operand);

    return dst;
}

static sf_ir_operand generate_literal(sf_ast_node_literal *lt) {
    const char *value = lt->value;

    if (lt->token_type == SF_TOKEN_TYPE_KW_TRUE) {
        value = "1";
    } else if (lt->token_type == SF_TOKEN_TYPE_KW_FALSE) {
        value = "0";
    }

    return new_immediate(lt->base.resolved, value);
}

static sf_ir_operand generate_identifier(sf_arena *arena, sf_ast_node_identifier *id) {
    const char *name = sf_path_name(&id->path);
    assert(name != NULL);

    sf_ir_operand op = {0};
    op.type = SF_IR_OPERAND_TYPE_VARIABLE;
    op.value_type = id->base.resolved;
    op.variable_name = sf_mangle_variable(arena, name, id->id);

    return op;
}

static void print_operand(sf_ir_operand op) {
    switch (op.type) {
        case SF_IR_OPERAND_TYPE_NONE: {
            break;
        }
        case SF_IR_OPERAND_TYPE_TEMPORARY: {
            printf("t%zu:%s", op.temporary_id, sf_type_primitive_name[op.value_type]);
            break;
        }
        case SF_IR_OPERAND_TYPE_VARIABLE: {
            printf("%s:%s", op.variable_name, sf_type_primitive_name[op.value_type]);
            break;
        }
        case SF_IR_OPERAND_TYPE_IMMEDIATE: {
            printf("%s:%s", op.immediate_value, sf_type_primitive_name[op.value_type]);
            break;
        }
        case SF_IR_OPERAND_TYPE_LABEL: {
            printf("L%zu", op.label_id);
            break;
        }
        case SF_IR_OPERAND_TYPE_FUNCTION: {
            printf("%s", op.function_name);
            break;
        }

        default: {
            break;
        }
    }
}

static void print_operations(const sf_ir_operation *operations, size_t count) {
    for (size_t i = 0; i < count; i++) {
        print_operation(&operations[i]);
    }
}

static void print_operation(const sf_ir_operation *op) {
    bool is_control_flow =
        op->opcode == SF_IR_OPCODE_LABEL || op->opcode == SF_IR_OPCODE_JMP_COND ||
        op->opcode == SF_IR_OPCODE_JMP_INCOND || op->opcode == SF_IR_OPCODE_RETURN ||
        op->opcode == SF_IR_OPCODE_PARAM;

    if (!is_control_flow && op->operand1.type != SF_IR_OPERAND_TYPE_NONE) {
        print_operand(op->operand1);
        printf(" = ");
    }

    const char *binary = binary_symbol(op->opcode);
    const char *unary = unary_symbol(op->opcode);

    if (binary != NULL) {
        print_operand(op->operand2);
        printf(" %s ", binary);
        print_operand(op->operand3);
    } else if (unary != NULL) {
        printf("%s", unary);
        print_operand(op->operand2);
    } else {
        switch (op->opcode) {
            case SF_IR_OPCODE_LABEL: {
                printf("label .L%zu:", op->operand1.label_id);
                break;
            }
            case SF_IR_OPCODE_JMP_COND: {
                printf("if not ");
                print_operand(op->operand2);
                printf(" jmp L%zu", op->operand1.label_id);
                break;
            }
            case SF_IR_OPCODE_JMP_INCOND: {
                printf("jmp L%zu", op->operand1.label_id);
                break;
            }
            case SF_IR_OPCODE_ASSIGN: {
                print_operand(op->operand2);
                break;
            }
            case SF_IR_OPCODE_CAST: {
                printf("cast ");
                print_operand(op->operand2);
                break;
            }
            case SF_IR_OPCODE_RETURN: {
                printf("return");

                if (op->operand1.type != SF_IR_OPERAND_TYPE_NONE) {
                    printf(" ");
                    print_operand(op->operand1);
                }

                break;
            }
            case SF_IR_OPCODE_PARAM: {
                printf("param ");
                print_operand(op->operand1);
                break;
            }
            case SF_IR_OPCODE_CALL: {
                printf("call ");
                print_operand(op->operand2);
                break;
            }

            default: {
                print_operand(op->operand2);
                printf(" ? ");
                print_operand(op->operand3);
                break;
            }
        }
    }

    printf("\n");
}

static const char *binary_symbol(sf_ir_opcode opcode) {
    switch (opcode) {
        case SF_IR_OPCODE_ADD: {
            return "+";
        }
        case SF_IR_OPCODE_SUB: {
            return "-";
        }
        case SF_IR_OPCODE_MULT: {
            return "*";
        }
        case SF_IR_OPCODE_DIV: {
            return "/";
        }
        case SF_IR_OPCODE_BITWISE_AND: {
            return "&";
        }
        case SF_IR_OPCODE_BITWISE_OR: {
            return "|";
        }
        case SF_IR_OPCODE_BITWISE_XOR: {
            return "^";
        }
        case SF_IR_OPCODE_BITWISE_RSHIFT: {
            return ">>";
        }
        case SF_IR_OPCODE_BITWISE_LSHIFT: {
            return "<<";
        }
        case SF_IR_OPCODE_LOGICAL_AND: {
            return "&&";
        }
        case SF_IR_OPCODE_LOGICAL_OR: {
            return "||";
        }
        case SF_IR_OPCODE_RELATIONAL_EQUAL: {
            return "==";
        }
        case SF_IR_OPCODE_RELATIONAL_NOT_EQUAL: {
            return "!=";
        }
        case SF_IR_OPCODE_RELATIONAL_LESS: {
            return "<";
        }
        case SF_IR_OPCODE_RELATIONAL_LESS_EQUAL: {
            return "<=";
        }
        case SF_IR_OPCODE_RELATIONAL_GREATER: {
            return ">";
        }
        case SF_IR_OPCODE_RELATIONAL_GREATER_EQUAL: {
            return ">=";
        }

        default: {
            return NULL;
        }
    }
}

static const char *unary_symbol(sf_ir_opcode opcode) {
    switch (opcode) {
        case SF_IR_OPCODE_NEGATE: {
            return "-";
        }
        case SF_IR_OPCODE_BITWISE_NOT: {
            return "~";
        }
        case SF_IR_OPCODE_LOGICAL_NOT: {
            return "!";
        }

        default: {
            return NULL;
        }
    }
}

static sf_ir_operand generate_call(
    sf_arena *arena, sf_ir_context *context, sf_ast_node_func_call *call,
    sf_ir_operand *hint
) {
    sf_ir_operand func_operand = {
        .type = SF_IR_OPERAND_TYPE_FUNCTION,
        .function_name = call->link_name,
        .value_type = call->base.resolved
    };

    if (call->argument_count > 0) {
        sf_ir_operand *arg_operands =
            sf_arena_alloc(arena, sizeof(sf_ir_operand) * call->argument_count);

        if (arg_operands == NULL) {
            sf_log_out_of_memory("N/A");

            return k_no_operand;
        }

        for (size_t i = 0; i < call->argument_count; i++) {
            arg_operands[i] = generate_expression(arena, context, call->arguments[i]);
        }

        for (size_t i = 0; i < call->argument_count; i++) {
            emit(
                arena, context,

                SF_IR_OPCODE_PARAM,

                arg_operands[i], k_no_operand, k_no_operand
            );
        }
    }

    sf_ir_operand dst_operand;

    if (call->base.resolved == SF_TYPE_PRIMITIVE_VOID) {
        dst_operand = k_no_operand;
    } else {
        if (hint != NULL) {
            dst_operand = *hint;
        } else {
            dst_operand = new_temporary(context, call->base.resolved);
        }
    }

    emit(
        arena, context,

        SF_IR_OPCODE_CALL,

        dst_operand, func_operand, k_no_operand
    );

    return dst_operand;
}

static void generate_namespace(
    sf_arena *arena, sf_ir_program *program, sf_ast_node_namespace *ns
) {
    for (size_t i = 0; i < ns->item_count; i++) {
        sf_ast_node *item = ns->items[i];

        if (item->type == SF_AST_NODE_TYPE_FUNC_DECL ||
            item->type == SF_AST_NODE_TYPE_NAMESPACE) {
            sf_ir_context unused = {0};
            generate_statement(arena, &unused, program, item);
        }
    }
}

static bool ends_with_return(const sf_ir_function *func) {
    if (func->operation_count > 0 &&
        func->operations[func->operation_count - 1].opcode == SF_IR_OPCODE_RETURN) {
        return true;
    }

    return false;
}

static bool has_definition(const sf_ir_program *ir, const char *name) {
    if (name == NULL) {
        return false;
    }

    for (size_t i = 0; i < ir->function_count; i++) {
        const sf_ir_function *func = &ir->functions[i];

        if (func->defined && strcmp(func->name, name) == 0) {
            return true;
        }
    }

    return false;
}

static bool has_extern(const sf_ir_program *ir, const char *name) {
    for (size_t i = 0; i < ir->extern_count; i++) {
        if (strcmp(ir->externs[i], name) == 0) {
            return true;
        }
    }

    return false;
}

static bool has_global(const sf_ir_program *ir, const char *name) {
    for (size_t i = 0; i < ir->global_count; i++) {
        if (strcmp(ir->globals[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static void collect_externs(sf_arena *arena, sf_ir_program *ir) {
    for (size_t f = 0; f < ir->function_count; f++) {
        const sf_ir_function *func = &ir->functions[f];

        if (func->qualifiers.is_extern) {
            add_extern(arena, ir, func->name);
        }
    }

    for (size_t f = 0; f < ir->function_count; f++) {
        const sf_ir_function *func = &ir->functions[f];

        for (size_t i = 0; i < func->operation_count; i++) {
            const sf_ir_operation *op = &func->operations[i];

            if (op->opcode != SF_IR_OPCODE_CALL) {
                continue;
            }

            add_extern(arena, ir, op->operand2.function_name);
        }
    }
}

static void collect_globals(sf_arena *arena, sf_ir_program *ir) {
    for (size_t f = 0; f < ir->function_count; f++) {
        const sf_ir_function *func = &ir->functions[f];

        if (!func->qualifiers.is_public || has_global(ir, func->name)) {
            continue;
        }

        if (ir->global_count >= ir->global_capacity) {
            size_t cap = ir->global_capacity == 0 ? 8 : ir->global_capacity * 2;

            const char **grown = sf_arena_grow_array(
                arena, ir->globals, ir->global_count, cap, sizeof(char *)
            );

            if (grown == NULL) {
                sf_log_out_of_memory("N/A");
                return;
            }

            ir->globals = grown;
            ir->global_capacity = cap;
        }

        ir->globals[ir->global_count++] = func->name;
    }
}

static void add_extern(sf_arena *arena, sf_ir_program *ir, const char *name) {
    if (name == NULL || has_extern(ir, name) || has_definition(ir, name)) {
        return;
    }

    if (ir->extern_count >= ir->extern_capacity) {
        size_t cap = ir->extern_capacity == 0 ? 8 : ir->extern_capacity * 2;

        const char **grown = sf_arena_grow_array(
            arena, ir->externs, ir->extern_count, cap, sizeof(char *)
        );

        if (grown == NULL) {
            sf_log_out_of_memory("N/A");
            return;
        }

        ir->externs = grown;
        ir->extern_capacity = cap;
    }

    ir->externs[ir->extern_count++] = name;
}
