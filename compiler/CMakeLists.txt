cmake_minimum_required(VERSION 3.16)

project(sulfur-compiler
    LANGUAGES C
)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

find_program(CCACHE_PROGRAM ccache)

set(SOURCES
    src/sulfur/driver/main.c
	src/sulfur/driver/flags.c
	src/sulfur/io/log.c
	src/sulfur/io/file.c
	src/sulfur/shared/type.c
	src/sulfur/shared/string.c
	src/sulfur/shared/operation.c
	src/sulfur/shared/arena.c
	src/sulfur/shared/path.c
	src/sulfur/pipeline/frontend/preprocessor/preprocessor.c
	src/sulfur/pipeline/frontend/lexer/lexer.c
	src/sulfur/pipeline/frontend/lexer/token.c
	src/sulfur/pipeline/frontend/ast/ast.c
	src/sulfur/pipeline/frontend/parser/parser.c
	src/sulfur/pipeline/frontend/parser/parser_stmt.c
	src/sulfur/pipeline/frontend/parser/parser_expr.c
	src/sulfur/pipeline/frontend/semantic/semantic.c
	src/sulfur/pipeline/frontend/semantic/semantic_expr.c
	src/sulfur/pipeline/frontend/semantic/semantic_const.c
	src/sulfur/pipeline/frontend/semantic/scope.c
	src/sulfur/pipeline/frontend/semantic/symbol.c
	src/sulfur/pipeline/frontend/semantic/namespace.c
	src/sulfur/pipeline/frontend/semantic/mangle.c
	src/sulfur/pipeline/midend/ir/ir.c
	src/sulfur/pipeline/midend/optimization/optimization.c
	src/sulfur/pipeline/midend/optimization/passes/constant_folding.c
	src/sulfur/pipeline/backend/codegen/codegen.c
	src/sulfur/pipeline/backend/codegen/stack.c
	src/sulfur/pipeline/backend/codegen/register.c
	src/sulfur/module/module.c
)

add_executable(sulfur-compiler ${SOURCES})

target_include_directories(sulfur-compiler PRIVATE
    include
)

option(ENABLE_SANITIZERS "Enable Sanitizers" OFF)

if(ENABLE_SANITIZERS)
    target_compile_options(sulfur-compiler PRIVATE
        -fsanitize=address,undefined,leak
        -fno-omit-frame-pointer
    )

    target_link_options(sulfur-compiler PRIVATE
        -fsanitize=address,undefined,leak
    )
endif()

if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

install(TARGETS sulfur-compiler
    RUNTIME DESTINATION bin
    COMPONENT compiler
)
