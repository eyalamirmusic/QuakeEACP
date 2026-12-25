# GNU style (GCC/Clang) compiler specific settings

# clang-cl takes MSVC style options and needs the MASM sources: msvc.cmake
if(MSVC)
    return()
endif()

if(NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" AND NOT CMAKE_C_COMPILER_ID MATCHES "^(Apple)?Clang$")
    return()
endif()

enable_language(ASM)

set(ASM_SOURCES
    ${SOURCE_DIR}/asm/ftola.c
    ${SOURCE_DIR}/asm/snapvector.c
)

# The engine's C (and sys_osx.m) only: several of these are C-only options,
# which GCC warns about on every C++ file of the eacp client (as msvc.cmake
# keeps its /W4 and friends to C).
set(_QEACP_C_LANGS "$<COMPILE_LANGUAGE:C,OBJC>")
add_compile_options("$<${_QEACP_C_LANGS}:-Wall;-Wimplicit;-Wshadow;-Wstrict-prototypes;-Wformat=2;-Wformat-security;-Wstrict-aliasing=2;-Wmissing-format-attribute;-Wdisabled-optimization;-Werror-implicit-function-declaration>")

add_compile_options("$<${_QEACP_C_LANGS}:-Wno-format-zero-length;-Wno-format-nonliteral>")
unset(_QEACP_C_LANGS)

# There are lots of instances of union based aliasing in the code
# that rely on the compiler not optimising them away, so disable it
add_compile_options(-fno-strict-aliasing)

# Apple clang still puts tentative definitions in common blocks, which ld64
# aligns to 32K when large (cmd_text_buf, gvm...) and then warns that it
# reduces that to the 16K segment alignment; GCC 10+ defaults to this already
add_compile_options("$<$<COMPILE_LANGUAGE:C,OBJC>:-fno-common>")

# This is necessary to hide all symbols unless explicitly exported
# via the Q_EXPORT macro
add_compile_options(-fvisibility=hidden)
