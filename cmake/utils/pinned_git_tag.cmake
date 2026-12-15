include_guard(GLOBAL)

# pinned_git_tag(<var> <pin> <doc> [EARLIER <old pin>...])
#
# Sets the cache variable <var> (a CPM GIT_TAG) to <pin>, the dependency's pin
# in the calling file, in a way a pin change reaches existing build dirs: a
# plain set(... CACHE) keeps the value an old configure stored, so a build dir
# would go on building the old pin after the file moved on.
#
# <var> follows <pin> while it is unset, empty or still the pin the last
# configure saw (kept in the INTERNAL <var>_DEFAULT_LAST). Anything else was set
# on purpose (-D<var>=...) and is kept, with a message, until it is set back to
# the pin or unset (-U<var>). EARLIER lists the pins the file had before this
# function was used: a build dir configured back then has no <var>_DEFAULT_LAST
# yet, and its value is one of them.
function(pinned_git_tag var pin doc)
    cmake_parse_arguments(PARSE_ARGV 3 arg "" "" "EARLIER")
    set(last "${${var}_DEFAULT_LAST}")
    set(follow FALSE)
    if(NOT DEFINED CACHE{${var}} OR "${${var}}" STREQUAL ""
            OR "${${var}}" STREQUAL "${pin}")
        set(follow TRUE)
    elseif(DEFINED CACHE{${var}_DEFAULT_LAST})
        if("${${var}}" STREQUAL "${last}")
            set(follow TRUE)
        endif()
    elseif("${${var}}" IN_LIST arg_EARLIER)
        set(follow TRUE)
    endif()

    if(follow)
        set(${var} "${pin}" CACHE STRING "${doc}" FORCE)
    else()
        # A -D without a type leaves the entry UNINITIALIZED.
        set_property(CACHE ${var} PROPERTY TYPE STRING)
        set_property(CACHE ${var} PROPERTY HELPSTRING "${doc}")
        message(STATUS "${var}=${${var}} overrides the pin ${pin} "
            "(-U${var} to follow the pin)")
    endif()
    set(${var}_DEFAULT_LAST "${pin}" CACHE INTERNAL
        "The ${var} pin at the last configure")
endfunction()
