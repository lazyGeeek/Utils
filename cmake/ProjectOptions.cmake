# Warnings, clang-tidy and instrumentation shared by all targets of this project.
# They are set per target so that third-party code is not affected.

include(CheckTools)

if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR "Debug" IN_LIST CMAKE_CONFIGURATION_TYPES)
    check_clang_tidy()
endif()

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR
        "TSan can't be combined with ASan. Enable only one of "
        "ENABLE_ASAN and ENABLE_TSAN.")
endif()

set(INSTRUMENTATION_FLAGS "")
if(ENABLE_ASAN) # ASan and UBSan
    list(APPEND INSTRUMENTATION_FLAGS
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -fno-omit-frame-pointer)
endif()
if(ENABLE_TSAN)
    list(APPEND INSTRUMENTATION_FLAGS
        -fsanitize=thread
        -fno-omit-frame-pointer)
endif()
if(ENABLE_COVERAGE)
    list(APPEND INSTRUMENTATION_FLAGS --coverage)
endif()
if(INSTRUMENTATION_FLAGS)
    check_instrumentation_flags(${INSTRUMENTATION_FLAGS})
endif()

function(set_project_options target)
    # Warnings are errors.
    if(MSVC) # clang-cl
        target_compile_options(${target} PRIVATE /WX) # Add /W4 for more warnings.
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wconversion -Wshadow -Werror)
    endif()

    # Run clang-tidy while compiling, in Debug only.
    set_target_properties(${target} PROPERTIES CXX_CLANG_TIDY
        "$<$<CONFIG:Debug>:${CLANG_TIDY_EXECUTABLE};--warnings-as-errors=*>")

    target_compile_options(${target} PRIVATE ${INSTRUMENTATION_FLAGS})
    target_link_options(${target} PRIVATE ${INSTRUMENTATION_FLAGS})

    # Coverage data from earlier runs doesn't match rebuilt code, and the program
    # fails when it tries to merge the two.
    if(ENABLE_COVERAGE)
        add_custom_command(TARGET ${target} PRE_LINK
            COMMAND "${CMAKE_COMMAND}"
                "-DDIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.dir"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RemoveCoverageData.cmake"
            VERBATIM)
    endif()
endfunction()
