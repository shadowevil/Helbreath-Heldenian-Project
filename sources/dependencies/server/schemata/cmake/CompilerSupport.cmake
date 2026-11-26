# Toolchain floor.
#
# Schemata targets C++20 and uses <format> for SQL emission and the <chrono>
# calendar types for its two datetime aliases. Both land later than the rest
# of C++20 in every standard library, so the floor is set by those two
# features rather than by the language version alone.
#
#   MSVC   19.29  (Visual Studio 2019 16.11)
#   GCC    13
#   Clang  17     (with libc++ 17, or libstdc++ 13)

function(schemata_require_toolchain)
    set(_ok TRUE)

    if(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
        if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.29)
            set(_ok FALSE)
            set(_need "MSVC 19.29 (Visual Studio 2019 16.11)")
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
            set(_ok FALSE)
            set(_need "GCC 13")
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 17)
            set(_ok FALSE)
            set(_need "Clang 17")
        endif()
    else()
        message(WARNING
            "Schemata has not been validated against ${CMAKE_CXX_COMPILER_ID}. "
            "C++20 <format> and <chrono> calendar support are required.")
    endif()

    if(NOT _ok)
        message(FATAL_ERROR
            "Schemata requires at least ${_need}; found "
            "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}.")
    endif()
endfunction()
