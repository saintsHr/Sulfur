cmake_minimum_required(VERSION 3.16)

project(sulfur-compiler
    LANGUAGES C
)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

find_program(CCACHE_PROGRAM ccache)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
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
