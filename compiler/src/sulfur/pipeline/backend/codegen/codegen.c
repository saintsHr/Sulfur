#include "sulfur/pipeline/backend/codegen/codegen.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sulfur/io/log.h"
#include "sulfur/pipeline/backend/codegen/literal.h"
#include "sulfur/pipeline/backend/codegen/register.h"
#include "sulfur/pipeline/backend/codegen/stack.h"
#include "sulfur/pipeline/midend/ir/ir.h"
#include "sulfur/shared/string.h"
#include "sulfur/shared/type.h"

#define FMT_SIZE 256

typedef struct sf_codegen {
    char *buff;
    size_t len;
    size_t capacity;

    sf_codegen_literal_list literals;
} sf_codegen;

static const size_t k_initial_capacity = 4096;

static void format_operand(
    char *dst_str, size_t max_len, sf_ir_operand op, const sf_stack_map *map
);
__attribute__((format(printf, 2, 3))) static void emitf(
    sf_codegen *codegen, const char *format, ...
);
static sf_stack_offset_size stack_offset(const sf_stack_map *map, const char *name);
static bool format_sse_operand(
    sf_codegen *codegen, sf_ir_operand operand, char *fmt, size_t fmt_size
);
static void load_large_immediate(
    sf_codegen *codegen, sf_ir_operand operand, uint8_t size, char *fmt, size_t fmt_size
);
static void emit_binary(
    sf_codegen *codegen, const char *mnemonic, sf_ir_operation op, const sf_stack_map *map
);
static void emit_mult(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_div(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_dividend_extension(sf_codegen *codegen, uint8_t size, bool is_signed);
static void emit_neg(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_not(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_not_on(sf_codegen *codegen, sf_ir_opcode opcode, const char *target);

static void emit_shift(
    sf_codegen *codegen, const char *mnemonic, sf_ir_operation op, const sf_stack_map *map
);
static void emit_rshift(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_lshift(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);

static void emit_convert(
    sf_codegen *codegen, sf_ir_operation op, const char *src_fmt, const char *dst_fmt
);
static void emit_convert_int_to_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
);
static void emit_convert_int_to_float(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
);
static void emit_convert_float_to_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
);
static void emit_convert_float_to_float(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
);

static void emit_assign(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);
static void emit_cast(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);

static void emit_relational(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
);

static void emit_label(sf_codegen *codegen, sf_ir_operation op);
static void emit_jmp_incond(sf_codegen *codegen, sf_ir_operation op);
static void emit_jmp_cond(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
);

static void emit_return(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map);

static void emit_function(sf_codegen *codegen, const sf_ir_function *func);

static void emit_call(
    sf_codegen *codegen, const sf_ir_operand *params, size_t param_count,
    sf_ir_operation call, const sf_stack_map *map
);

static void emit_stack_arg(
    sf_codegen *codegen, sf_ir_operand param, const sf_stack_map *map
);

static void emit_operations(
    sf_codegen *codegen, const sf_ir_operation *operations, size_t count,
    const sf_stack_map *map
);

static void emit_float_literals(sf_codegen *codegen);

static sf_stack_offset_size frame_size(const sf_stack_map *map);

static const char *sf_float_load_inst(uint8_t size);
static const char *sf_float_convert_inst(uint8_t src, uint8_t dst);
static const char *sf_int_to_float_inst(uint8_t size);
static const char *sf_float_to_int_inst(uint8_t size);

static size_t next_convert_label(void);

static void emit_load_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt
);

char *sf_codegen_run(
    const sf_ir_program *program, const sf_compilation_options *options
) {
    if (program == NULL || options == NULL) {
        return NULL;
    }

    sf_codegen codegen = {0};

    codegen.capacity = k_initial_capacity;
    codegen.len = 0;
    codegen.buff = malloc(codegen.capacity);

    if (codegen.buff == NULL) {
        return NULL;
    }

    codegen.buff[0] = '\0';

    if (program->extern_count > 0 || program->global_count > 0 ||
        program->function_count > 0) {
        emitf(&codegen, "bits 64\n");
    }

    if (program->extern_count > 0) {
        emitf(&codegen, "\n");

        for (size_t i = 0; i < program->extern_count; i++) {
            emitf(&codegen, "extern %s\n", program->externs[i]);
        }
    }
    if (program->global_count > 0) {
        emitf(&codegen, "\n");

        for (size_t i = 0; i < program->global_count; i++) {
            emitf(&codegen, "global %s\n", program->globals[i]);
        }
    }

    if (program->function_count > 0) {
        emitf(&codegen, "\n");
        emitf(&codegen, "section .text\n");

        for (size_t i = 0; i < program->function_count; i++) {
            emit_function(&codegen, &program->functions[i]);
        }
    }

    if (program->function_count > 0 || codegen.literals.float_literal_count > 0) {
        emitf(&codegen, "\n");
        emitf(&codegen, "section .data\n");
        emitf(&codegen, "\n");

        emit_float_literals(&codegen);
    }

    sf_codegen_literal_list_free(&codegen.literals);

    return codegen.buff;
}

static void format_operand(
    char *dst_str, size_t max_len, sf_ir_operand op, const sf_stack_map *map
) {
    dst_str[0] = '\0';

    uint8_t size = sf_type_primitive_width_bytes(op.value_type);
    const char *prefix = sf_size_prefix_string[sf_size_prefix_from_size(size)];

    switch (op.type) {
        case SF_IR_OPERAND_TYPE_IMMEDIATE: {
            if (sf_type_primitive_is_float(op.value_type)) {
                snprintf(
                    dst_str, max_len, "__float%d__(%s)", size * 8, op.immediate_value
                );
            } else {
                snprintf(dst_str, max_len, "%s", op.immediate_value);
            }
            break;
        }
        case SF_IR_OPERAND_TYPE_VARIABLE: {
            snprintf(
                dst_str, max_len, "%s [rbp%+" PRId64 "]", prefix,
                stack_offset(map, op.variable_name)
            );
            break;
        }
        case SF_IR_OPERAND_TYPE_TEMPORARY: {
            char temp_name[32];
            snprintf(temp_name, sizeof(temp_name), "t%zu", op.temporary_id);

            snprintf(
                dst_str, max_len, "%s [rbp%+" PRId64 "]", prefix,
                stack_offset(map, temp_name)
            );
            break;
        }

        default: {
            break;
        }
    }
}

static void emitf(sf_codegen *codegen, const char *format, ...) {
    char stack_buffer[512];

    va_list args;
    va_list args_copy;

    va_start(args, format);
    va_copy(args_copy, args);

    int needed = vsnprintf(stack_buffer, sizeof(stack_buffer), format, args);
    va_end(args);

    if (needed < 0) {
        va_end(args_copy);
        return;
    }

    if ((size_t)needed < sizeof(stack_buffer)) {
        va_end(args_copy);

        sf_string_push(stack_buffer, &codegen->buff, &codegen->len, &codegen->capacity);

        return;
    }

    char *heap_buffer = malloc((size_t)needed + 1);

    if (heap_buffer == NULL) {
        va_end(args_copy);
        sf_log_out_of_memory("N/A");
        return;
    }

    vsnprintf(heap_buffer, (size_t)needed + 1, format, args_copy);
    va_end(args_copy);

    sf_string_push(heap_buffer, &codegen->buff, &codegen->len, &codegen->capacity);

    free(heap_buffer);
}

static sf_stack_offset_size stack_offset(const sf_stack_map *map, const char *name) {
    sf_stack_offset_size offset = sf_stack_lookup(map, name);

    if (offset == 0) {
        sf_log(
            "Internal Error", "'%s' has no stack slot.",
            "This is an internal compiler error, not user-related.", NULL,
            SF_LOG_CODE_GENERAL_INTERNAL_ERROR, (sf_span){0}, SF_LOG_SEVERITY_FATAL, name
        );
    }

    return offset;
}

static bool format_sse_operand(
    sf_codegen *codegen, sf_ir_operand operand, char *fmt, size_t fmt_size
) {
    if (operand.type != SF_IR_OPERAND_TYPE_IMMEDIATE) {
        return true;
    }

    size_t id = sf_codegen_literal_new_float(
        &codegen->literals, operand.value_type, operand.immediate_value
    );

    if (id == SIZE_MAX) {
        return false;
    }

    snprintf(fmt, fmt_size, "[rel fl_%zu]", id);

    return true;
}

static void load_large_immediate(
    sf_codegen *codegen, sf_ir_operand operand, uint8_t size, char *fmt, size_t fmt_size
) {
    if (
        operand.type != SF_IR_OPERAND_TYPE_IMMEDIATE ||
        size < 8 ||
        sf_type_primitive_is_float(operand.value_type)
    ) {
        return;
    }

    long long value = strtoll(operand.immediate_value, NULL, 10);

    if (value >= INT32_MIN && value <= INT32_MAX) {
        return;
    }

    emitf(codegen, "\tmov rcx, %s\n", fmt);
    snprintf(fmt, fmt_size, "rcx");
}

static void emit_binary(
    sf_codegen *codegen, const char *mnemonic, sf_ir_operation op, const sf_stack_map *map
) {
    char src1_fmt[FMT_SIZE], src2_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(src2_fmt, sizeof(src2_fmt), op.operand3, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);

    if (sf_type_primitive_is_float(op.operand1.value_type)) {
        bool is_f32 = size == 4;

        const char *move_instr = is_f32 ? "movss" : "movsd";
        const char *arith_instr = NULL;

        if (op.opcode == SF_IR_OPCODE_ADD) {
            arith_instr = is_f32 ? "addss" : "addsd";
        } else if (op.opcode == SF_IR_OPCODE_SUB) {
            arith_instr = is_f32 ? "subss" : "subsd";
        } else {
            return;
        }

        const char *reg = sf_register_string[sf_register_from_size(size, true)];

        if (
            !format_sse_operand(codegen, op.operand2, src1_fmt, sizeof(src1_fmt)) ||
            !format_sse_operand(codegen, op.operand3, src2_fmt, sizeof(src2_fmt))
        ) {
            return;
        }

        emitf(codegen, "\t%s %s, %s\n", move_instr, reg, src1_fmt);
        emitf(codegen, "\t%s %s, %s\n", arith_instr, reg, src2_fmt);
        emitf(codegen, "\t%s %s, %s\n", move_instr, dst_fmt, reg);

        return;
    }

    load_large_immediate(codegen, op.operand3, size, src2_fmt, sizeof(src2_fmt));

    bool src2_in_memory = op.operand3.type == SF_IR_OPERAND_TYPE_VARIABLE ||
                          op.operand3.type == SF_IR_OPERAND_TYPE_TEMPORARY;

    if (strcmp(dst_fmt, src1_fmt) == 0 && !src2_in_memory) {
        emitf(codegen, "\t%s %s, %s\n", mnemonic, dst_fmt, src2_fmt);
        return;
    }

    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
    emitf(codegen, "\t%s %s, %s\n", mnemonic, reg_str, src2_fmt);
    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_mult(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map) {
    char src1_fmt[FMT_SIZE], src2_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(src2_fmt, sizeof(src2_fmt), op.operand3, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);

    if (sf_type_primitive_is_float(op.operand1.value_type)) {
        bool is_f32 = size == 4;

        const char *move_instr = is_f32 ? "movss" : "movsd";
        const char *mul_instr = is_f32 ? "mulss" : "mulsd";

        const char *reg = sf_register_string[sf_register_from_size(size, true)];

        if (
            !format_sse_operand(codegen, op.operand2, src1_fmt, sizeof(src1_fmt)) ||
            !format_sse_operand(codegen, op.operand3, src2_fmt, sizeof(src2_fmt))
        ) {
            return;
        }

        emitf(codegen, "\t%s %s, %s\n", move_instr, reg, src1_fmt);
        emitf(codegen, "\t%s %s, %s\n", mul_instr, reg, src2_fmt);
        emitf(codegen, "\t%s %s, %s\n", move_instr, dst_fmt, reg);

        return;
    }

    if (size == 1) {
        const char *mul_instr =
            sf_type_primitive_is_signed(op.operand1.value_type) ? "imul" : "mul";

        emitf(codegen, "\tmov al, %s\n", src1_fmt);

        if (op.operand3.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
            emitf(codegen, "\tmov cl, %s\n", src2_fmt);
            emitf(codegen, "\t%s cl\n", mul_instr);
        } else {
            emitf(codegen, "\t%s %s\n", mul_instr, src2_fmt);
        }

        emitf(codegen, "\tmov %s, al\n", dst_fmt);
        return;
    }

    load_large_immediate(codegen, op.operand3, size, src2_fmt, sizeof(src2_fmt));

    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
    emitf(codegen, "\timul %s, %s\n", reg_str, src2_fmt);
    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_div(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map) {
    char src1_fmt[FMT_SIZE], src2_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(src2_fmt, sizeof(src2_fmt), op.operand3, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);

    if (sf_type_primitive_is_float(op.operand1.value_type)) {
        bool is_f32 = size == 4;

        const char *move_instr = is_f32 ? "movss" : "movsd";
        const char *div_instr = is_f32 ? "divss" : "divsd";

        const char *reg = sf_register_string[sf_register_from_size(size, true)];

        if (
            !format_sse_operand(codegen, op.operand2, src1_fmt, sizeof(src1_fmt)) ||
            !format_sse_operand(codegen, op.operand3, src2_fmt, sizeof(src2_fmt))
        ) {
            return;
        }

        emitf(codegen, "\t%s %s, %s\n", move_instr, reg, src1_fmt);
        emitf(codegen, "\t%s %s, %s\n", div_instr, reg, src2_fmt);
        emitf(codegen, "\t%s %s, %s\n", move_instr, dst_fmt, reg);

        return;
    }

    bool is_signed = sf_type_primitive_is_signed(op.operand1.value_type);
    const char *div_instr = is_signed ? "idiv" : "div";

    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
    emit_dividend_extension(codegen, size, is_signed);

    if (op.operand3.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
        const char *reg = sf_register_string[sf_register_counter_from_size(size)];

        emitf(codegen, "\tmov %s, %s\n", reg, src2_fmt);
        emitf(codegen, "\t%s %s\n", div_instr, reg);
    } else {
        emitf(codegen, "\t%s %s\n", div_instr, src2_fmt);
    }

    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_dividend_extension(sf_codegen *codegen, uint8_t size, bool is_signed) {
    switch (size) {
        case 8: {
            emitf(codegen, is_signed ? "\tcqo\n" : "\txor rdx, rdx\n");
            break;
        }
        case 4: {
            emitf(codegen, is_signed ? "\tcdq\n" : "\txor edx, edx\n");
            break;
        }
        case 2: {
            emitf(codegen, is_signed ? "\tcwd\n" : "\txor dx, dx\n");
            break;
        }
        case 1: {
            emitf(codegen, is_signed ? "\tcbw\n" : "\tmov ah, 0\n");
            break;
        }

        default: {
            break;
        }
    }
}

static void emit_neg(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map) {
    char src1_fmt[FMT_SIZE];
    char dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);

    if (sf_type_primitive_is_float(op.operand1.value_type)) {
        bool is_f32 = size == 4;

        const char *move_instr = is_f32 ? "movss" : "movsd";
        const char *xor_instr = is_f32 ? "xorps" : "xorpd";
        const char *reg = sf_register_string[sf_register_from_size(size, true)];

        if (op.operand2.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
            size_t id = sf_codegen_literal_new_float(
                &codegen->literals, op.operand1.value_type, op.operand2.immediate_value
            );

            if (id == SIZE_MAX) {
                return;
            }

            emitf(codegen, "\t%s %s, [rel fl_%zu]\n", move_instr, reg, id);
        } else {
            emitf(codegen, "\t%s %s, %s\n", move_instr, reg, src1_fmt);
        }

        emitf(
            codegen, "\t%s %s, [rel fl_sign_%s]\n", xor_instr, reg, is_f32 ? "f32" : "f64"
        );

        emitf(codegen, "\t%s %s, %s\n", move_instr, dst_fmt, reg);

        return;
    }

    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
    emitf(codegen, "\tneg %s\n", reg_str);
    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_not(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map) {
    char src1_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    if (strcmp(dst_fmt, src1_fmt) == 0) {
        emit_not_on(codegen, op.opcode, dst_fmt);
        return;
    }

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);
    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
    emit_not_on(codegen, op.opcode, reg_str);
    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_not_on(sf_codegen *codegen, sf_ir_opcode opcode, const char *target) {
    if (opcode == SF_IR_OPCODE_BITWISE_NOT) {
        emitf(codegen, "\tnot %s\n", target);
    } else {
        emitf(codegen, "\txor %s, 1\n", target);
    }
}

static void emit_shift(
    sf_codegen *codegen, const char *mnemonic, sf_ir_operation op, const sf_stack_map *map
) {
    char src1_fmt[FMT_SIZE], src2_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(src2_fmt, sizeof(src2_fmt), op.operand3, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);
    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);

    if (op.operand3.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
        emitf(codegen, "\t%s %s, %s\n", mnemonic, reg_str, src2_fmt);
    } else {
        uint8_t src2_size = sf_type_primitive_width_bytes(op.operand3.value_type);
        const char *reg = sf_register_string[sf_register_counter_from_size(src2_size)];

        emitf(codegen, "\tmov %s, %s\n", reg, src2_fmt);
        emitf(codegen, "\t%s %s, cl\n", mnemonic, reg_str);
    }

    emitf(codegen, "\tmov %s, %s\n", dst_fmt, reg_str);
}

static void emit_rshift(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    const char *mnemonic = sf_type_primitive_is_signed(op.operand1.value_type) ? "sar" : "shr";

    emit_shift(codegen, mnemonic, op, map);
}

static void emit_lshift(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    emit_shift(codegen, "shl", op, map);
}

static void emit_convert(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
) {
    bool is_src_float = sf_type_primitive_is_float(op.operand2.value_type);
    bool is_dst_float = sf_type_primitive_is_float(op.operand1.value_type);

    if (is_src_float && is_dst_float) {
        emit_convert_float_to_float(codegen, op, src_fmt, dst_fmt);
    } else if (!is_src_float && is_dst_float) {
        emit_convert_int_to_float(codegen, op, src_fmt, dst_fmt);
    } else if (is_src_float && !is_dst_float) {
        emit_convert_float_to_int(codegen, op, src_fmt, dst_fmt);
    } else {
        emit_convert_int_to_int(codegen, op, src_fmt, dst_fmt);
    }
}

static void emit_convert_int_to_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
) {
    uint8_t dst_size = sf_type_primitive_width_bytes(op.operand1.value_type);

    const char *dst_reg = sf_register_string[sf_register_from_size(dst_size, false)];

    emit_load_int(codegen, op, src_fmt);

    emitf(codegen, "\tmov %s, %s\n", dst_fmt, dst_reg);
}

static void emit_convert_int_to_float(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
) {
    uint8_t src_size = sf_type_primitive_width_bytes(op.operand2.value_type);
    uint8_t dst_size = sf_type_primitive_width_bytes(op.operand1.value_type);

    bool is_signed = sf_type_primitive_is_signed(op.operand2.value_type);

    const char *rax = sf_register_string[sf_register_from_size(8, false)];
    const char *dst_reg = sf_register_string[sf_register_from_size(dst_size, true)];

    const char *convert_inst = sf_int_to_float_inst(dst_size);

    emit_load_int(codegen, op, src_fmt);

    if (src_size == 8 && !is_signed) {
        size_t label_id = next_convert_label();

        emitf(codegen, "\ttest rax, rax\n");
        emitf(codegen, "\tjs ..@u64_big_%zu\n", label_id);
        emitf(codegen, "\t%s %s, %s\n", convert_inst, dst_reg, rax);
        emitf(codegen, "\tjmp ..@u64_end_%zu\n", label_id);
        emitf(codegen, "..@u64_big_%zu:\n", label_id);
        emitf(codegen, "\tmov rdx, rax\n");
        emitf(codegen, "\tand edx, 1\n");
        emitf(codegen, "\tshr rax, 1\n");
        emitf(codegen, "\tor rax, rdx\n");
        emitf(codegen, "\t%s %s, %s\n", convert_inst, dst_reg, rax);
        emitf(
            codegen,
            "\t%s %s, %s\n",
            dst_size == 4 ? "addss" : "addsd",
            dst_reg,
            dst_reg
        );
        emitf(codegen, "..@u64_end_%zu:\n", label_id);
    } else {
        emitf(codegen, "\t%s %s, %s\n", convert_inst, dst_reg, rax);
    }

    emitf(
        codegen,
        "\t%s %s, %s\n",
        sf_float_load_inst(dst_size),
        dst_fmt,
        dst_reg
    );
}

static void emit_convert_float_to_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
) {
    uint8_t src_size = sf_type_primitive_width_bytes(op.operand2.value_type);
    uint8_t dst_size = sf_type_primitive_width_bytes(op.operand1.value_type);

    bool is_signed = sf_type_primitive_is_signed(op.operand1.value_type);

    uint8_t work_size = dst_size == 8 || (dst_size == 4 && !is_signed) ? 8 : 4;

    const char *src_reg = sf_register_string[sf_register_from_size(src_size, true)];
    const char *work_reg = sf_register_string[sf_register_from_size(work_size, false)];
    const char *dst_reg = sf_register_string[sf_register_from_size(dst_size, false)];

    char literal_src[64];

    if (op.operand2.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
        size_t literal_id = sf_codegen_literal_new_float(
            &codegen->literals,
            op.operand2.value_type,
            op.operand2.immediate_value
        );

        if (literal_id == SIZE_MAX) return;

        snprintf(
            literal_src,
            sizeof(literal_src),
            "[rel fl_%zu]",
            literal_id
        );

        src_fmt = literal_src;
    }

    emitf(
        codegen,
        "\t%s %s, %s\n",
        sf_float_load_inst(src_size),
        src_reg,
        src_fmt
    );

    if (dst_size == 8 && !is_signed) {
        size_t label_id = next_convert_label();

        if (src_size == 4) {
            emitf(codegen, "\tmov eax, 0x5F000000\n");
            emitf(codegen, "\tmovd xmm1, eax\n");
        } else {
            emitf(codegen, "\tmov rax, 0x43E0000000000000\n");
            emitf(codegen, "\tmovq xmm1, rax\n");
        }

        emitf(codegen, "\t%s %s, xmm1\n", src_size == 4 ? "comiss" : "comisd", src_reg);
        emitf(codegen, "\tjae ..@f2u_big_%zu\n", label_id);
        emitf(codegen, "\t%s %s, %s\n", sf_float_to_int_inst(src_size), work_reg, src_reg);
        emitf(codegen, "\tjmp ..@f2u_end_%zu\n", label_id);
        emitf(codegen, "..@f2u_big_%zu:\n", label_id);
        emitf(codegen, "\t%s %s, xmm1\n", src_size == 4 ? "subss" : "subsd", src_reg);
        emitf(codegen, "\t%s %s, %s\n", sf_float_to_int_inst(src_size), work_reg, src_reg);
        emitf(codegen, "\tbtc %s, 63\n", work_reg);
        emitf(codegen, "..@f2u_end_%zu:\n", label_id);
    } else {
        emitf(
            codegen,
            "\t%s %s, %s\n",
            sf_float_to_int_inst(src_size),
            work_reg,
            src_reg
        );
    }

    emitf(codegen, "\tmov %s, %s\n", dst_fmt, dst_reg);
}

static void emit_convert_float_to_float(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt,
    const char *dst_fmt
) {
    uint8_t src_size = sf_type_primitive_width_bytes(op.operand2.value_type);
    uint8_t dst_size = sf_type_primitive_width_bytes(op.operand1.value_type);

    const char *src_reg = sf_register_string[sf_register_from_size(src_size, true)];
    const char *dst_reg = sf_register_string[sf_register_from_size(dst_size, true)];

    char literal_src[64];

    if (op.operand2.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
        size_t literal_id = sf_codegen_literal_new_float(
            &codegen->literals,
            op.operand2.value_type,
            op.operand2.immediate_value
        );

        if (literal_id == SIZE_MAX) return;

        snprintf(
            literal_src,
            sizeof(literal_src),
            "[rel fl_%zu]",
            literal_id
        );

        src_fmt = literal_src;
    }

    emitf(
        codegen,
        "\t%s %s, %s\n",
        sf_float_load_inst(src_size),
        src_reg, src_fmt
    );

    if (src_size != dst_size) {
        const char *convert_inst = sf_float_convert_inst(src_size, dst_size);

        if (convert_inst == NULL) {
            sf_log(
                "Internal Error",
                "Unsupported float conversion: %u -> %u bytes.",
                "This is an internal compiler error, not user-related.",
                NULL,
                SF_LOG_CODE_GENERAL_INTERNAL_ERROR,
                (sf_span){0},
                SF_LOG_SEVERITY_FATAL,
                src_size,
                dst_size
            );

            return;
        }

        emitf(
            codegen,
            "\t%s %s, %s\n",
            convert_inst,
            dst_reg,
            src_reg
        );
    }

    emitf(
        codegen,
        "\t%s %s, %s\n",
        sf_float_load_inst(dst_size),
        dst_fmt,
        dst_reg
    );
}

static void emit_assign(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    char src_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src_fmt, sizeof(src_fmt), op.operand2, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    if (strcmp(src_fmt, dst_fmt) == 0) {
        return;
    }

    emit_convert(codegen, op, src_fmt, dst_fmt);
}

static void emit_cast(sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map) {
    char src_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src_fmt, sizeof(src_fmt), op.operand2, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    emit_convert(codegen, op, src_fmt, dst_fmt);
}

static void emit_relational(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    char src1_fmt[FMT_SIZE], src2_fmt[FMT_SIZE], dst_fmt[FMT_SIZE];

    format_operand(src1_fmt, sizeof(src1_fmt), op.operand2, map);
    format_operand(src2_fmt, sizeof(src2_fmt), op.operand3, map);
    format_operand(dst_fmt, sizeof(dst_fmt), op.operand1, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand2.value_type);

    bool is_float = sf_type_primitive_is_float(op.operand2.value_type);
    bool is_signed = !is_float && sf_type_primitive_is_signed(op.operand2.value_type);

    const char *set_instr = NULL;

    switch (op.opcode) {
        case SF_IR_OPCODE_RELATIONAL_EQUAL: {
            set_instr = "sete";
            break;
        }
        case SF_IR_OPCODE_RELATIONAL_NOT_EQUAL: {
            set_instr = "setne";
            break;
        }
        case SF_IR_OPCODE_RELATIONAL_LESS: {
            set_instr = is_signed ? "setl" : "setb";
            break;
        }
        case SF_IR_OPCODE_RELATIONAL_LESS_EQUAL: {
            set_instr = is_signed ? "setle" : "setbe";
            break;
        }
        case SF_IR_OPCODE_RELATIONAL_GREATER: {
            set_instr = is_signed ? "setg" : "seta";
            break;
        }
        case SF_IR_OPCODE_RELATIONAL_GREATER_EQUAL: {
            set_instr = is_signed ? "setge" : "setae";
            break;
        }

        default: {
            sf_log(
                "Internal Error", "Unreachable opcode %d in emit_relational.",
                "This is an internal compiler error, not user-related.", NULL,
                SF_LOG_CODE_GENERAL_INTERNAL_ERROR, (sf_span){0}, SF_LOG_SEVERITY_FATAL,
                op.opcode
            );
        }
    }

    if (is_float) {
        if (!format_sse_operand(codegen, op.operand2, src1_fmt, sizeof(src1_fmt)) ||
            !format_sse_operand(codegen, op.operand3, src2_fmt, sizeof(src2_fmt))) {
            return;
        }

        const char *lhs = src1_fmt;
        const char *rhs = src2_fmt;

        if (op.opcode == SF_IR_OPCODE_RELATIONAL_LESS ||
            op.opcode == SF_IR_OPCODE_RELATIONAL_LESS_EQUAL) {
            lhs = src2_fmt;
            rhs = src1_fmt;
            set_instr = op.opcode == SF_IR_OPCODE_RELATIONAL_LESS ? "seta" : "setae";
        }

        const char *reg = sf_register_string[sf_register_from_size(size, true)];

        emitf(codegen, "\t%s %s, %s\n", sf_float_load_inst(size), reg, lhs);
        emitf(codegen, "\t%s %s, %s\n", size == 4 ? "ucomiss" : "ucomisd", reg, rhs);
        emitf(codegen, "\t%s al\n", set_instr);

        if (op.opcode == SF_IR_OPCODE_RELATIONAL_EQUAL) {
            emitf(codegen, "\tsetnp cl\n");
            emitf(codegen, "\tand al, cl\n");
        } else if (op.opcode == SF_IR_OPCODE_RELATIONAL_NOT_EQUAL) {
            emitf(codegen, "\tsetp cl\n");
            emitf(codegen, "\tor al, cl\n");
        }
    } else {
        const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

        load_large_immediate(codegen, op.operand3, size, src2_fmt, sizeof(src2_fmt));

        emitf(codegen, "\tmov %s, %s\n", reg_str, src1_fmt);
        emitf(codegen, "\tcmp %s, %s\n", reg_str, src2_fmt);
        emitf(codegen, "\t%s al\n", set_instr);
    }

    emitf(codegen, "\tmov %s, al\n", dst_fmt);
}

static void emit_label(sf_codegen *codegen, sf_ir_operation op) {
    emitf(codegen, ".L%zu:\n", op.operand1.label_id);
}

static void emit_jmp_incond(sf_codegen *codegen, sf_ir_operation op) {
    emitf(codegen, "\tjmp .L%zu\n", op.operand1.label_id);
}

static void emit_jmp_cond(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    char cond_fmt[FMT_SIZE];

    format_operand(cond_fmt, sizeof(cond_fmt), op.operand2, map);

    uint8_t size = sf_type_primitive_width_bytes(op.operand2.value_type);
    const char *reg_str = sf_register_string[sf_register_from_size(size, false)];

    emitf(codegen, "\tmov %s, %s\n", reg_str, cond_fmt);
    emitf(codegen, "\tcmp %s, 0\n", reg_str);
    emitf(codegen, "\tje .L%zu\n", op.operand1.label_id);
}

static void emit_return(
    sf_codegen *codegen, sf_ir_operation op, const sf_stack_map *map
) {
    if (op.operand1.type != SF_IR_OPERAND_TYPE_NONE) {
        uint8_t size = sf_type_primitive_width_bytes(op.operand1.value_type);
        const char *reg = sf_register_string[sf_register_from_size(size, false)];

        char fmt[FMT_SIZE];
        format_operand(fmt, sizeof(fmt), op.operand1, map);

        emitf(codegen, "\tmov %s, %s\n", reg, fmt);
    }

    emitf(codegen, "\tmov rsp, rbp\n");
    emitf(codegen, "\tpop rbp\n");
    emitf(codegen, "\tret\n");
}

static void emit_function(sf_codegen *codegen, const sf_ir_function *func) {
    if (func->qualifiers.is_extern) {
        return;
    }

    if (func->operation_count == 0) {
        return;
    }

    sf_stack_map map = {0};
    sf_stack_populate(
        &map, func->parameters, func->parameter_count, func->operations,
        func->operation_count
    );

    emitf(codegen, "\n");

    emitf(codegen, "%s:\n", func->name);
    emitf(codegen, "\tpush rbp\n");
    emitf(codegen, "\tmov rbp, rsp\n");
    emitf(codegen, "\tsub rsp, %" PRId64 "\n", frame_size(&map));

    if (func->parameter_count > 0) {
        for (size_t i = 0; i < func->parameter_count; i++) {
            const char *name = func->parameters[i].name;
            uint8_t size = sf_type_primitive_width_bytes(func->parameters[i].type);

            const char *prefix = sf_size_prefix_string[sf_size_prefix_from_size(size)];
            sf_stack_offset_size offset = stack_offset(&map, name);

            if (i < 6) {
                const char *reg = sf_register_string[sf_register_param((uint8_t)i, size)];

                emitf(codegen, "\tmov %s [rbp%+" PRId64 "], %s\n", prefix, offset, reg);
            } else {
                sf_stack_offset_size arg_offset = 16 + (sf_stack_offset_size)(i - 6) * 8;
                const char *reg = sf_register_string[sf_register_from_size(size, false)];

                emitf(
                    codegen, "\tmov %s, %s [rbp+%" PRId64 "]\n", reg, prefix, arg_offset
                );

                emitf(codegen, "\tmov %s [rbp%+" PRId64 "], %s\n", prefix, offset, reg);
            }
        }
    }

    emit_operations(codegen, func->operations, func->operation_count, &map);

    sf_stack_free(&map);
}

static void emit_call(
    sf_codegen *codegen, const sf_ir_operand *params, size_t param_count,
    sf_ir_operation call, const sf_stack_map *map
) {
    size_t stack_args = param_count > 6 ? param_count - 6 : 0;
    size_t padding = stack_args % 2;

    if (padding > 0) {
        emitf(codegen, "\tsub rsp, 8\n");
    }

    for (size_t i = param_count; i > 6; i--) {
        emit_stack_arg(codegen, params[i - 1], map);
    }

    size_t reg_count = param_count < 6 ? param_count : 6;

    for (size_t i = 0; i < reg_count; i++) {
        sf_ir_operand param = params[i];

        char fmt[FMT_SIZE];
        format_operand(fmt, sizeof(fmt), param, map);

        uint8_t size = sf_type_primitive_width_bytes(param.value_type);
        uint8_t reg_size = size <= 2 ? 4 : size;
        const char *reg = sf_register_string[sf_register_param((uint8_t)i, reg_size)];

        if (size <= 2 && param.type != SF_IR_OPERAND_TYPE_IMMEDIATE) {
            const char *ext =
                sf_type_primitive_is_signed(param.value_type) ? "movsx" : "movzx";
            emitf(codegen, "\t%s %s, %s\n", ext, reg, fmt);
        } else {
            emitf(codegen, "\tmov %s, %s\n", reg, fmt);
        }
    }

    emitf(codegen, "\tcall %s\n", call.operand2.function_name);

    if (stack_args + padding > 0) {
        emitf(codegen, "\tadd rsp, %zu\n", (stack_args + padding) * 8);
    }

    if (call.operand1.type != SF_IR_OPERAND_TYPE_NONE) {
        char fmt[FMT_SIZE];
        format_operand(fmt, sizeof(fmt), call.operand1, map);

        uint8_t size = sf_type_primitive_width_bytes(call.operand1.value_type);
        const char *reg = sf_register_string[sf_register_from_size(size, false)];

        emitf(codegen, "\tmov %s, %s\n", fmt, reg);
    }
}

static void emit_operations(
    sf_codegen *codegen, const sf_ir_operation *operations, size_t count,
    const sf_stack_map *map
) {
    static const size_t k_params_alloc_size = 8;

    sf_ir_operand *params = malloc(k_params_alloc_size * sizeof(sf_ir_operand));
    size_t param_capacity = k_params_alloc_size;
    size_t param_count = 0;

    if (params == NULL) {
        sf_log_out_of_memory("N/A");

        goto cleanup;
    }

    for (size_t i = 0; i < count; i++) {
        sf_ir_operation op = operations[i];

        switch (op.opcode) {
            case SF_IR_OPCODE_ADD: {
                emit_binary(codegen, "add", op, map);
                break;
            }
            case SF_IR_OPCODE_SUB: {
                emit_binary(codegen, "sub", op, map);
                break;
            }
            case SF_IR_OPCODE_MULT: {
                emit_mult(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_DIV: {
                emit_div(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_NEGATE: {
                emit_neg(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_AND:
            case SF_IR_OPCODE_LOGICAL_AND: {
                emit_binary(codegen, "and", op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_OR:
            case SF_IR_OPCODE_LOGICAL_OR: {
                emit_binary(codegen, "or", op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_XOR: {
                emit_binary(codegen, "xor", op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_RSHIFT: {
                emit_rshift(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_LSHIFT: {
                emit_lshift(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_BITWISE_NOT:
            case SF_IR_OPCODE_LOGICAL_NOT: {
                emit_not(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_RELATIONAL_EQUAL:
            case SF_IR_OPCODE_RELATIONAL_NOT_EQUAL:
            case SF_IR_OPCODE_RELATIONAL_LESS:
            case SF_IR_OPCODE_RELATIONAL_LESS_EQUAL:
            case SF_IR_OPCODE_RELATIONAL_GREATER:
            case SF_IR_OPCODE_RELATIONAL_GREATER_EQUAL: {
                emit_relational(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_LABEL: {
                emit_label(codegen, op);
                break;
            }
            case SF_IR_OPCODE_JMP_INCOND: {
                emit_jmp_incond(codegen, op);
                break;
            }
            case SF_IR_OPCODE_JMP_COND: {
                emit_jmp_cond(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_ASSIGN: {
                emit_assign(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_CAST: {
                emit_cast(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_RETURN: {
                emit_return(codegen, op, map);
                break;
            }
            case SF_IR_OPCODE_CALL: {
                emit_call(codegen, params, param_count, op, map);
                param_count = 0;
                break;
            }
            case SF_IR_OPCODE_PARAM: {
                if (param_capacity <= param_count) {
                    sf_ir_operand *arr = realloc(
                        params,
                        (param_capacity + k_params_alloc_size) * sizeof(sf_ir_operand)
                    );

                    if (arr == NULL) {
                        sf_log_out_of_memory("N/A");

                        goto cleanup;
                    }

                    param_capacity += k_params_alloc_size;
                    params = arr;
                }

                params[param_count++] = op.operand1;

                break;
            }

            default: {
                break;
            }
        }
    }

cleanup:
    {
        free(params);
        param_capacity = 0;
        param_count = 0;
    }
}

static void emit_float_literals(sf_codegen *codegen) {
    sf_codegen_literal_list *list = &codegen->literals;

    if (list->float_literal_count > 0) {
        for (size_t i = 0; i < list->float_literal_count; i++) {
            sf_codegen_literal_float *literal = &list->float_literals[i];

            const char *directive = "";

            switch (literal->type) {
                case SF_TYPE_PRIMITIVE_F32:
                    directive = "dd";
                    break;

                case SF_TYPE_PRIMITIVE_F64:
                    directive = "dq";
                    break;

                default:
                    break;
            }

            emitf(codegen, "\tfl_%zu: %s %s\n", literal->id, directive, literal->value);
        }

        emitf(codegen, "\n");
    }

    emitf(codegen, "\talign 16\n");
    emitf(codegen, "\tfl_sign_f32: dd 0x80000000, 0, 0, 0\n");
    emitf(codegen, "\talign 16\n");
    emitf(codegen, "\tfl_sign_f64: dq 0x8000000000000000, 0\n");
}

static void emit_stack_arg(
    sf_codegen *codegen, sf_ir_operand param, const sf_stack_map *map
) {
    char fmt[FMT_SIZE];
    format_operand(fmt, sizeof(fmt), param, map);

    uint8_t size = sf_type_primitive_width_bytes(param.value_type);
    bool is_imm = param.type == SF_IR_OPERAND_TYPE_IMMEDIATE;

    if (is_imm || size == 8) {
        emitf(codegen, "\tmov rax, %s\n", fmt);
    } else if (size == 4) {
        emitf(codegen, "\tmov eax, %s\n", fmt);
    } else {
        const char *ext = sf_type_primitive_is_signed(param.value_type) ? "movsx" : "movzx";
        emitf(codegen, "\t%s rax, %s\n", ext, fmt);
    }

    emitf(codegen, "\tpush rax\n");
}

static sf_stack_offset_size frame_size(const sf_stack_map *map) {
    sf_stack_offset_size stack_size = 0;

    for (sf_stack_map_size i = 0; i < map->entry_count; i++) {
        sf_stack_offset_size abs_offset = -map->entries[i].offset;

        if (abs_offset > stack_size) {
            stack_size = abs_offset;
        }
    }

    stack_size = (stack_size + 15) / 16 * 16;

    return stack_size;
}

static const char *sf_float_load_inst(uint8_t size) {
    return size == 4 ? "movss" : "movsd";
}

static const char *sf_float_convert_inst(uint8_t src, uint8_t dst) {
    if (src == 4 && dst == 8) return "cvtss2sd";
    if (src == 8 && dst == 4) return "cvtsd2ss";

    return NULL;
}

static const char *sf_int_to_float_inst(uint8_t size) {
    return size == 4 ? "cvtsi2ss" : "cvtsi2sd";
}

static const char *sf_float_to_int_inst(uint8_t size) {
    return size == 4 ? "cvttss2si" : "cvttsd2si";
}

static size_t next_convert_label(void) {
    static size_t label_id = 0;
    return label_id++;
}

static void emit_load_int(
    sf_codegen *codegen,
    sf_ir_operation op,
    const char *src_fmt
) {
    uint8_t src_size = sf_type_primitive_width_bytes(op.operand2.value_type);

    bool is_signed = sf_type_primitive_is_signed(op.operand2.value_type);

    const char *eax = sf_register_string[sf_register_from_size(4, false)];
    const char *rax = sf_register_string[sf_register_from_size(8, false)];
    const char *src_reg = sf_register_string[sf_register_from_size(src_size, false)];

    if (op.operand2.type == SF_IR_OPERAND_TYPE_IMMEDIATE) {
        emitf(codegen, "\tmov %s, %s\n", src_reg, src_fmt);

        if (src_size == 8) return;

        src_fmt = src_reg;
    }

    if (src_size == 8) {
        emitf(codegen, "\tmov %s, %s\n", rax, src_fmt);
    } else if (src_size == 4 && is_signed) {
        emitf(codegen, "\tmovsxd %s, %s\n", rax, src_fmt);
    } else if (src_size == 4) {
        emitf(codegen, "\tmov %s, %s\n", eax, src_fmt);
    } else if (is_signed) {
        emitf(codegen, "\tmovsx %s, %s\n", rax, src_fmt);
    } else {
        emitf(codegen, "\tmovzx %s, %s\n", eax, src_fmt);
    }
}
