# MSVC compiler specific settings, for cl and clang-cl: the MSVC variable is
# set for both, while clang-cl's compiler ID is "Clang"

if(NOT MSVC)
    return()
endif()

include(utils/arch)

if(ARCH STREQUAL "x86_64")
    enable_language(ASM_MASM)

    set(ASM_SOURCES
        ${SOURCE_DIR}/asm/snapvector.asm
        ${SOURCE_DIR}/asm/ftola.asm
        ${SOURCE_DIR}/asm/vm_x86_64.asm
    )
endif()

# Baseline warnings
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/W4>")

# C4267: 'var' : conversion from 'size_t' to 'type', possible loss of data
# There are way too many of these to realistically deal with them
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/wd4267>")

# C4206: nonstandard extension used: translation unit is empty
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/wd4206>")

# C4324: 'struct': structure was padded due to alignment specifier
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/wd4324>")

# C4200: nonstandard extension used: zero-sized array in struct/union
add_compile_options("$<$<COMPILE_LANGUAGE:C>:/wd4200>")

# The definitions below are for ioq3's C only, like the options above: the C++
# in code/eacp/ (and eacp/MakeASound, which are added before this file runs
# anyway) must not see them.

# MSVC doesn't understand __inline__, which libjpeg uses
add_compile_definitions("$<$<COMPILE_LANGUAGE:C>:__inline__=inline>")

# It's unlikely that we'll move to the _s variants, so stop the warning
add_compile_definitions("$<$<COMPILE_LANGUAGE:C>:_CRT_SECURE_NO_WARNINGS>")

# The sockets platform abstraction layer necessarily uses deprecated APIs
add_compile_definitions("$<$<COMPILE_LANGUAGE:C>:_WINSOCK_DEPRECATED_NO_WARNINGS>")
