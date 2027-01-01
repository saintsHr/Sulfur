#include "sulfur/pipeline/frontend/lexer/lexer.h"
#include "sulfur/pipeline/frontend/parser/parser_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "sulfur/io/log.h"
#include "sulfur/pipeline/frontend/ast/ast.h"
#include "sulfur/pipeline/frontend/lexer/token.h"
#include "sulfur/shared/string.h"

#define IMPORT_PATH_SIZE 512

static sf_ast_node *parse_expr_stmt(sf_parser *p);
static sf_ast_node *parse_decl(sf_parser *p);
static sf_ast_node *parse_var_decl(
    sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr
);
static sf_ast_node *parse_func_decl(
    sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr
);
static sf_ast_node *parse_var_assign(sf_parser *p);
static sf_ast_node *parse_if(sf_parser *p);
static sf_ast_node *parse_while(sf_parser *p);
static sf_ast_node *parse_return(sf_parser *p);
static sf_ast_node *parse_block(sf_parser *p);
static sf_ast_node *parse_namespace(sf_parser *p);
static sf_ast_node *parse_struct(sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr);
static sf_ast_node *parse_struct_field(sf_parser *p);

static sf_qualifiers parse_qualifiers(sf_parser *p);
static sf_attributes parse_attributes(sf_parser *p);
static sf_ast_node *parse_import(sf_parser *p);

static void report_repeated_qual(const sf_parser *p, sf_token token);
static void report_repeated_attr(const sf_parser *p, sf_token token);

static void skip_invalid_import(sf_parser *p);
static sf_ast_node_identifier *clone_path_identifier(
    sf_parser *p, const sf_ast_node_var_assign *assign
);
static bool path_followed_by_assign(const sf_parser *p);

sf_ast_node *sf_parser_parse_top_level(sf_parser *p) {
    const sf_token *token = sf_parser_peek(p);

    if (
        sf_token_is_fn(*token) ||
        sf_token_is_struct(*token) ||
        sf_token_is_qual(*token) ||
        sf_token_is_attr(*token)
    ) {
        sf_ast_node *node = parse_decl(p);

        if (node == NULL) {
            sf_parser_recover_top_level(p);
        };

        return node;
    }

    if (sf_token_is_import(*token)) {
        sf_ast_node *node = parse_import(p);

        if (node == NULL) {
            sf_parser_recover_top_level(p);
        };

        return node;
    }

    if (sf_token_is_namespace(*token)) {
        sf_ast_node *node = parse_namespace(p);
        return node;
    }

    sf_log(
        "Unexpected Token", "Token not allowed in top-level.",
        "Follow the language grammar.", p->filename, SF_LOG_CODE_PARSER_UNEXPECTED_TOKEN,
        token->span, SF_LOG_SEVERITY_ERROR
    );

    sf_parser_recover_top_level(p);

    return NULL;
}

sf_ast_node *sf_parser_parse_statement(sf_parser *p) {
    const sf_token *token = sf_parser_peek(p);

    if (sf_token_is_type(*token) || sf_token_is_fn(*token) || sf_token_is_qual(*token)) {
        return parse_decl(p);
    }

    if (path_followed_by_assign(p)) {
        return parse_var_assign(p);
    }

    if (sf_token_is_block(*token)) {
        return parse_block(p);
    }

    if (sf_token_is_if(*token)) {
        return parse_if(p);
    }

    if (sf_token_is_while(*token)) {
        return parse_while(p);
    }

    if (sf_token_is_return(*token)) {
        return parse_return(p);
    }

    return parse_expr_stmt(p);
}

void sf_parser_recover_top_level(sf_parser *p) {
    if (sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF) {
        p->current++;
    }

    int depth = 0;

    while (sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF) {
        switch (sf_parser_peek(p)->type) {
            case SF_TOKEN_TYPE_LBRACE: {
                depth++;
                p->current++;
                break;
            }

            case SF_TOKEN_TYPE_RBRACE: {
                if (depth > 0) {
                    depth--;
                }
                p->current++;
                break;
            }

            case SF_TOKEN_TYPE_SEMICOLON: {
                p->current++;
                if (depth == 0) {
                    return;
                }
                break;
            }

            case SF_TOKEN_TYPE_KW_FN:
            case SF_TOKEN_TYPE_KW_I8:
            case SF_TOKEN_TYPE_KW_I16:
            case SF_TOKEN_TYPE_KW_I32:
            case SF_TOKEN_TYPE_KW_I64:
            case SF_TOKEN_TYPE_KW_U8:
            case SF_TOKEN_TYPE_KW_U16:
            case SF_TOKEN_TYPE_KW_U32:
            case SF_TOKEN_TYPE_KW_U64:
            case SF_TOKEN_TYPE_KW_BOOL: {
                if (depth == 0) {
                    return;
                }
                p->current++;
                break;
            }

            default: {
                p->current++;
                break;
            }
        }
    }
}

static sf_ast_node *parse_expr_stmt(sf_parser *p) {
    sf_ast_node *expr = sf_parser_parse_expression(p);

    if (expr == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_SEMICOLON)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return expr;
}

static sf_ast_node *parse_decl(sf_parser *p) {
    sf_attributes attr = parse_attributes(p);
    sf_qualifiers quals = parse_qualifiers(p);

    const sf_token *token = sf_parser_peek(p);

    if (sf_token_is_fn(*token)) {
        return parse_func_decl(p, quals, attr);
    }

    if (sf_token_is_struct(*token)) {
        return parse_struct(p, quals, attr);
    }

    if (sf_token_is_type(*token)) {
        return parse_var_decl(p, quals, attr);
    }

    sf_parser_report_unexpected(
        p, token, "a declaration", "Expected a variable declaration."
    );

    sf_parser_recover_statement(p);
    return NULL;
}

static sf_ast_node *parse_var_decl(
    sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr
) {
    sf_type_primitive type;

    if (!sf_parser_expect_type(p, &type, "a type keyword", "Use any type keyword.")) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    const sf_token *name_token = sf_parser_expect_identifier(
        p, "an identifier",
        "Variable names cannot be reserved keywords, symbols, or numbers."
    );

    if (name_token == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *value = NULL;

    if (sf_parser_match(p, SF_TOKEN_TYPE_EQUAL)) {
        value = sf_parser_parse_expression(p);

        if (value == NULL) {
            sf_parser_recover_statement(p);
            return NULL;
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_SEMICOLON)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)sf_ast_node_new_var_decl(
        p->arena, name_token->value, type, value, qualifiers, attr, name_token->span
    );
}

static sf_ast_node *parse_var_assign(sf_parser *p) {
    sf_ast_node_var_assign *assign =
        sf_ast_node_new_var_assign(p->arena, NULL, sf_parser_peek(p)->span);

    if (assign == NULL || !sf_parser_parse_path(p, &assign->path)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    const sf_token *op_token = sf_parser_advance(p);

    sf_ast_node *rhs = sf_parser_parse_expression(p);

    if (rhs == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *value = rhs;

    if (op_token->type != SF_TOKEN_TYPE_EQUAL) {
        sf_operation_type op = sf_token_to_binary_op(*op_token);

        if (op == SF_OPERATION_TYPE_UNRESOLVED) {
            return NULL;
        }

        sf_ast_node_identifier *lhs = clone_path_identifier(p, assign);

        if (lhs == NULL) {
            return NULL;
        }

        value = (sf_ast_node *)sf_ast_node_new_binary(
            p->arena, (sf_ast_node *)lhs, rhs, op, op_token->span
        );

        if (value == NULL) {
            return NULL;
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_SEMICOLON)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    assign->value = value;

    return (sf_ast_node *)assign;
}

static sf_ast_node *parse_if(sf_parser *p) {
    const sf_token *token = sf_parser_advance(p);

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *condition = sf_parser_parse_expression(p);

    if (condition == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_RPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *branch_then = parse_block(p);

    if (branch_then == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *branch_else = NULL;

    if (sf_parser_match(p, SF_TOKEN_TYPE_KW_ELSE)) {
        if (sf_parser_peek(p)->type == SF_TOKEN_TYPE_KW_IF) {
            branch_else = parse_if(p);
        } else {
            branch_else = parse_block(p);
        }

        if (branch_else == NULL) {
            sf_parser_recover_statement(p);
            return NULL;
        }
    }

    return (sf_ast_node *)sf_ast_node_new_if(
        p->arena, condition, branch_then, branch_else, token->span
    );
}

static sf_ast_node *parse_while(sf_parser *p) {
    const sf_token *token = sf_parser_advance(p);

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *condition = sf_parser_parse_expression(p);

    if (condition == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_RPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node *branch_do = parse_block(p);

    if (branch_do == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)sf_ast_node_new_while(
        p->arena, condition, branch_do, token->span
    );
}

static sf_ast_node *parse_func_decl(
    sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr
) {
    const sf_token *fn_token = sf_parser_advance(p);

    const sf_token *name_token =
        sf_parser_expect_identifier(p, "a function name", "Follow the language syntax.");

    if (name_token == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    sf_ast_node_func_decl *func = sf_ast_node_new_func_decl(
        p->arena, name_token->value, SF_TYPE_PRIMITIVE_UNRESOLVED, qualifiers, attr,
        fn_token->span
    );

    if (func == NULL) {
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    if (sf_parser_peek(p)->type != SF_TOKEN_TYPE_RPAREN) {
        while (true) {
            sf_qualifiers param_qualifiers = parse_qualifiers(p);

            sf_type_primitive param_type;

            if (!sf_parser_expect_type(
                    p, &param_type, "a type name", "Follow the language syntax."
                )) {
                sf_parser_recover_statement(p);
                return NULL;
            }

            const sf_token *param_name_token = sf_parser_expect_identifier(
                p, "an identifier", "Follow the language syntax."
            );

            if (param_name_token == NULL) {
                sf_parser_recover_statement(p);
                return NULL;
            }

            char *param_name = sf_string_dup_arena(p->arena, param_name_token->value);

            if (param_name == NULL) {
                sf_log_out_of_memory(p->filename);

                return NULL;
            }

            sf_parameter param = {
                .name = param_name,
                .type = param_type,
                .qualifiers = param_qualifiers,
                .id = 0
            };

            sf_ast_node_func_decl_add_parameter(p->arena, func, param);

            if (!sf_parser_match(p, SF_TOKEN_TYPE_COMMA)) {
                break;
            }
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_RPAREN)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    const sf_token *ret_token = sf_parser_peek(p);

    if (sf_token_is_type(*ret_token)) {
        func->return_type = sf_token_to_type(*ret_token);
        sf_parser_advance(p);
    } else if (
        ret_token->type == SF_TOKEN_TYPE_LBRACE ||
        ret_token->type == SF_TOKEN_TYPE_SEMICOLON
    ) {
        func->return_type = SF_TYPE_PRIMITIVE_VOID;
    } else {
        sf_parser_report_unexpected(
            p, ret_token, "'{', ';', or type name", "Follow the language syntax."
        );

        sf_parser_recover_statement(p);
        return NULL;
    }

    const sf_token *end_token = sf_parser_peek(p);

    if (end_token->type == SF_TOKEN_TYPE_LBRACE) {
        sf_ast_node *block = parse_block(p);

        if (block == NULL) {
            sf_parser_recover_statement(p);
            return NULL;
        }

        func->body = block;
    } else if (end_token->type == SF_TOKEN_TYPE_SEMICOLON) {
        func->body = NULL;
        sf_parser_advance(p);
    } else {
        sf_parser_report_unexpected(
            p, end_token, "'{' or ';'", "Follow the language syntax."
        );

        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)func;
}

static sf_ast_node *parse_return(sf_parser *p) {
    const sf_token *token = sf_parser_advance(p);
    sf_ast_node *value = NULL;

    if (sf_parser_peek(p)->type != SF_TOKEN_TYPE_SEMICOLON) {
        value = sf_parser_parse_expression(p);

        if (value == NULL) {
            sf_parser_recover_statement(p);
            return NULL;
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_SEMICOLON)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)sf_ast_node_new_return(p->arena, value, token->span);
}

static sf_ast_node *parse_block(sf_parser *p) {
    sf_ast_node_block *block = sf_ast_node_new_block(p->arena, sf_parser_peek(p)->span);

    if (block == NULL) {
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LBRACE)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    while (sf_parser_peek(p)->type != SF_TOKEN_TYPE_RBRACE &&
           sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF) {
        size_t start = p->current;
        sf_ast_node *stmt = sf_parser_parse_statement(p);

        if (stmt != NULL) {
            sf_ast_node_block_add_statement(p->arena, block, stmt);
        } else if (p->current == start) {
            sf_parser_advance(p);
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_RBRACE)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)block;
}

static sf_ast_node *parse_namespace(sf_parser *p) {
    sf_parser_advance(p);

    if (sf_parser_peek(p)->type == SF_TOKEN_TYPE_COLON_COLON) {
        sf_log(
            "Invalid Namespace", "Namespace names cannot start with '::'.",
            "Remove the leading '::'.", p->filename, SF_LOG_CODE_PARSER_INVALID_NAMESPACE,
            sf_parser_peek(p)->span, SF_LOG_SEVERITY_ERROR
        );

        sf_parser_advance(p);
    }

    const sf_token *token_seg = sf_parser_expect_identifier(
        p, "a namespace name", "Namespace names are identifiers separated by '::'."
    );

    if (token_seg == NULL) {
        return NULL;
    }

    sf_ast_node_namespace *ns = sf_ast_node_new_namespace(p->arena, token_seg->span);

    if (ns == NULL) {
        return NULL;
    }

    if (!sf_path_add_segment(p->arena, &ns->path, token_seg->value, token_seg->span)) {
        return NULL;
    }

    while (sf_parser_match(p, SF_TOKEN_TYPE_COLON_COLON)) {
        const sf_token *token = sf_parser_expect_identifier(
            p, "a name after '::'", "Namespace names are identifiers separated by '::'."
        );

        if (token == NULL) {
            return NULL;
        }

        if (!sf_path_add_segment(p->arena, &ns->path, token->value, token->span)) {
            return NULL;
        }
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LBRACE)) {
        return NULL;
    }

    while (sf_parser_peek(p)->type != SF_TOKEN_TYPE_RBRACE &&
           sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF) {
        const sf_token *token = sf_parser_peek(p);
        size_t start = p->current;
        sf_ast_node *item = NULL;

        if (token->type != SF_TOKEN_TYPE_KW_IMPORT) {
            item = sf_parser_parse_top_level(p);
        } else {
            sf_log(
                "Invalid Import", "Imports are not allowed inside namespaces.",
                "Move the import somewhere else or remove it.", p->filename,
                SF_LOG_CODE_PARSER_INVALID_IMPORT, token->span, SF_LOG_SEVERITY_ERROR
            );

            skip_invalid_import(p);
        }

        if (item != NULL) {
            sf_ast_node_namespace_add_item(p->arena, ns, item);
        } else if (p->current == start) {
            sf_parser_advance(p);
        }
    }

    sf_parser_expect(p, SF_TOKEN_TYPE_RBRACE);

    return (sf_ast_node *)ns;
}

static sf_ast_node *parse_struct(sf_parser *p, sf_qualifiers qualifiers, sf_attributes attr) {
    sf_parser_advance(p);

    const sf_token *token_ident = sf_parser_expect_identifier(
        p, "a struct name", "Struct names are identifiers."
    );

    if (token_ident == NULL) {
        return NULL;
    }

    sf_ast_node_struct *st = sf_ast_node_new_struct(
        p->arena,
        token_ident->value,
        qualifiers,
        attr,
        token_ident->span
    );

    if (st == NULL) {
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_LBRACE)) {
        return NULL;
    }

    while (
        sf_parser_peek(p)->type != SF_TOKEN_TYPE_RBRACE &&
        sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF
    ) {
        size_t start = p->current;

        sf_ast_node_struct_field *field = (sf_ast_node_struct_field *)parse_struct_field(p);

        if (field == NULL) {
            sf_parser_recover_statement(p);

            if (p->current == start) {
                sf_parser_advance(p);
            }

            continue;
        }

        sf_ast_node_struct_add_field(p->arena, st, field);
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_RBRACE)) {
        return NULL;
    }

    return (sf_ast_node *)st;
}

static sf_ast_node *parse_struct_field(sf_parser *p) {
    sf_type_primitive type;

    if (!sf_parser_expect_type(p, &type, "a type keyword", "Use any type keyword.")) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    const sf_token *name_token = sf_parser_expect_identifier(
        p, "an identifier",
        "Field names cannot be reserved keywords, symbols, or numbers."
    );

    if (name_token == NULL) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_SEMICOLON)) {
        sf_parser_recover_statement(p);
        return NULL;
    }

    return (sf_ast_node *)sf_ast_node_new_struct_field(
        p->arena, name_token->value, type, name_token->span
    );
}

static sf_qualifiers parse_qualifiers(sf_parser *p) {
    sf_qualifiers quals = {0};

    while (true) {
        const sf_token *token = sf_parser_peek(p);

        switch (token->type) {
            case SF_TOKEN_TYPE_KW_MUT: {
                if (quals.is_mutable == true) {
                    report_repeated_qual(p, *token);
                } else {
                    quals.is_mutable = true;
                }
                break;
            }

            case SF_TOKEN_TYPE_KW_PUB: {
                if (quals.is_public == true) {
                    report_repeated_qual(p, *token);
                } else {
                    quals.is_public = true;
                }
                break;
            }

            case SF_TOKEN_TYPE_KW_EXTERN: {
                if (quals.is_extern == true) {
                    report_repeated_qual(p, *token);
                } else {
                    quals.is_extern = true;
                }
                break;
            }

            default: {
                return quals;
            }
        }

        sf_parser_advance(p);
    }
}

static sf_attributes parse_attributes(sf_parser *p) {
    sf_attributes attr = {0};

    while (sf_parser_match(p, SF_TOKEN_TYPE_AT)) {
        const sf_token *token = sf_parser_expect_identifier(
            p, "an identifier",
            "attributes must start with '@' followed by a valid attribute name"
        );

        if (token == NULL) {
            break;
        }

        if (strcmp(token->value, SF_PARSER_ATTR_STR_NO_MANGLE) == 0) {
            if (attr.no_mangle == true) {
                report_repeated_attr(p, *token);
            } else {
                attr.no_mangle = true;
            }

            continue;
        }

        sf_log(
            "Invalid Attribute", "'%s' is not a valid attribute.",
            "Remove or replace this attribute.", p->filename,
            SF_LOG_CODE_PARSER_INVALID_ATTRIBUTE, token->span, SF_LOG_SEVERITY_ERROR,
            token->value
        );
    }

    return attr;
}

static sf_ast_node *parse_import(sf_parser *p) {
    const sf_token *token_import = sf_parser_peek(p);

    if (!sf_parser_expect(p, SF_TOKEN_TYPE_KW_IMPORT)) {
        return NULL;
    }

    char path[IMPORT_PATH_SIZE] = {0};
    size_t path_len = 0;

    bool expect_identifier = true;

    while (true) {
        const sf_token *token = sf_parser_peek(p);

        if (token->type == SF_TOKEN_TYPE_SEMICOLON) {
            if (expect_identifier) {
                sf_parser_report_unexpected(
                    p, token, "identifier",
                    "Import paths must contain valid "
                    "identifiers separated by dots, "
                    "ending with ';'."
                );
                return NULL;
            }

            sf_parser_advance(p);
            break;
        }

        if (expect_identifier) {
            if (token->type != SF_TOKEN_TYPE_IDENTIFIER) {
                sf_parser_report_unexpected(
                    p, token, "identifier",
                    "Import paths must contain valid "
                    "identifiers separated by dots, "
                    "ending with ';'."
                );
                return NULL;
            }

            token = sf_parser_advance(p);

            size_t len = strlen(token->value);

            if (path_len + len >= IMPORT_PATH_SIZE) {
                return NULL;
            }

            memcpy(path + path_len, token->value, len);
            path_len += len;

            expect_identifier = false;
        } else {
            if (token->type != SF_TOKEN_TYPE_DOT) {
                sf_parser_report_unexpected(
                    p, token, "'.' or ';'",
                    "Import paths must contain valid "
                    "identifiers separated by dots, "
                    "ending with ';'."
                );

                return NULL;
            }

            token = sf_parser_advance(p);

            if (path_len + 1 >= IMPORT_PATH_SIZE) {
                return NULL;
            }

            path[path_len++] = '/';
            expect_identifier = true;
        }
    }

    static const char extension[] = ".slfr";
    const size_t extension_len = sizeof(extension) - 1;

    if (path_len + extension_len >= IMPORT_PATH_SIZE) {
        return NULL;
    }

    memcpy(path + path_len, extension, extension_len + 1);

    return (sf_ast_node *)sf_ast_node_new_import(p->arena, path, token_import->span);
}

static void report_repeated_qual(const sf_parser *p, sf_token token) {
    sf_log(
        "Repeated Qualifier",
        "Declaration has 2 or more occurencies of the '%s' qualifier.",
        "Remove all duplicated qualifiers.", p->filename,
        SF_LOG_CODE_PARSER_REPEATED_QUALIFIER, token.span, SF_LOG_SEVERITY_WARNING,
        sf_lexer_token_type_name(token.type)
    );
}

static void report_repeated_attr(const sf_parser *p, sf_token token) {
    sf_log(
        "Repeated Attribute",
        "Declaration has 2 or more occurencies of the '%s' attribute.",
        "Remove all duplicated attributes.", p->filename,
        SF_LOG_CODE_PARSER_REPEATED_ATTRIBUTE, token.span, SF_LOG_SEVERITY_WARNING,
        token.value
    );
}

static void skip_invalid_import(sf_parser *p) {
    sf_parser_advance(p);

    while (sf_parser_peek(p)->type != SF_TOKEN_TYPE_SEMICOLON &&
           sf_parser_peek(p)->type != SF_TOKEN_TYPE_RBRACE &&
           sf_parser_peek(p)->type != SF_TOKEN_TYPE_EOF) {
        sf_parser_advance(p);
    }

    if (sf_parser_peek(p)->type == SF_TOKEN_TYPE_SEMICOLON) {
        sf_parser_advance(p);
    }
}

static sf_ast_node_identifier *clone_path_identifier(
    sf_parser *p, const sf_ast_node_var_assign *assign
) {
    sf_ast_node_identifier *id = sf_ast_node_new_identifier(p->arena, assign->base.span);

    if (id == NULL) {
        return NULL;
    }

    id->path.is_global = assign->path.is_global;

    for (size_t i = 0; i < assign->path.segment_count; i++) {
        const sf_path_segment *seg = &assign->path.segments[i];

        if (!sf_path_add_segment(p->arena, &id->path, seg->name, seg->span)) {
            return NULL;
        }
    }

    return id;
}

static bool path_followed_by_assign(const sf_parser *p) {
    size_t i = p->current;
    const sf_token *t = p->tokens.tokens;

    if (t[i].type == SF_TOKEN_TYPE_COLON_COLON) {
        i++;
    }

    while (t[i].type == SF_TOKEN_TYPE_IDENTIFIER) {
        i++;

        if (t[i].type != SF_TOKEN_TYPE_COLON_COLON) {
            break;
        }

        i++;
    }

    return i > p->current && sf_token_is_assign(t[i]);
}
