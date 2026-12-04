# The compiler warnings every module uses.

add_library(sa_warnings INTERFACE)
add_library(sa::warnings ALIAS sa_warnings)

if(MSVC)
    target_compile_options(sa_warnings INTERFACE
        /W4
        /permissive-
        /Zc:__cplusplus
        /utf-8
        /wd4251
    )
    if(SA_WARNINGS_AS_ERRORS)
        target_compile_options(sa_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(sa_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wconversion
        -Wsign-conversion
        -Wnon-virtual-dtor
        -Wold-style-cast
    )
    if(SA_WARNINGS_AS_ERRORS)
        target_compile_options(sa_warnings INTERFACE -Werror)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
        target_compile_options(sa_warnings INTERFACE -Wno-maybe-uninitialized)
    endif()
endif()
