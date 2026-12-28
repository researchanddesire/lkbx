# This file was automatically generated for projects
# without default 'CMakeLists.txt' file.

FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.*)

idf_component_register(SRCS ${app_sources})

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=unused-function
    -Wno-error=unused-variable
    -Wno-error=unknown-pragmas
    # Every line of the state machine's table (state/LKBX.h) nests its templates
    # two levels deeper. GCC stops at 900 by itself, and the table is past that.
    $<$<COMPILE_LANGUAGE:CXX>:-ftemplate-depth=1800>
)
