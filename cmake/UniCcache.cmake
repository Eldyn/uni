include_guard(GLOBAL)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    file(RELATIVE_PATH UNI_SOURCE_RELATIVE_TO_BUILD
        "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
    string(REGEX REPLACE "/$" "" UNI_SOURCE_RELATIVE_TO_BUILD
        "${UNI_SOURCE_RELATIVE_TO_BUILD}")
    # INFO: ccache does not hash the value of a prefix map, so a change here
    #       needs one build with CCACHE_RECACHE=1 to replace stale objects.
    add_compile_options("-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=.")
    if(UNI_SOURCE_RELATIVE_TO_BUILD)
        add_compile_options(
            "-fmacro-prefix-map=${UNI_SOURCE_RELATIVE_TO_BUILD}=.")
    endif()
endif()

if(NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(UNI_CCACHE_PROGRAM ccache)
    if(UNI_CCACHE_PROGRAM)
        set(UNI_CCACHE_ENVIRONMENT "CCACHE_BASEDIR=${CMAKE_SOURCE_DIR}")
        # INFO: debug info records the build directory, so only a build
        #       without it may share objects across directories.
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            list(APPEND UNI_CCACHE_ENVIRONMENT "CCACHE_NOHASHDIR=1")
        endif()
        set(CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND}" "-E" "env"
            ${UNI_CCACHE_ENVIRONMENT}
            "${UNI_CCACHE_PROGRAM}"
        )
    endif()
endif()
