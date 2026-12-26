include_guard(GLOBAL)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    file(RELATIVE_PATH UNI_SOURCE_RELATIVE_TO_BUILD
        "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
    string(REGEX REPLACE "/$" "" UNI_SOURCE_RELATIVE_TO_BUILD
        "${UNI_SOURCE_RELATIVE_TO_BUILD}")
    add_compile_options(
        "-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=."
        "-fmacro-prefix-map=${UNI_SOURCE_RELATIVE_TO_BUILD}=."
    )
endif()

if(NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(UNI_CCACHE_PROGRAM ccache)
    if(UNI_CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND}" "-E" "env"
            "CCACHE_BASEDIR=${CMAKE_SOURCE_DIR}"
            "CCACHE_NOHASHDIR=1"
            "ccache"
        )
    endif()
endif()
