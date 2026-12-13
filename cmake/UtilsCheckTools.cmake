function(utils_check_build_tools)
    if(CMAKE_GENERATOR MATCHES "^Ninja")
        find_program(CMAKE_MAKE_PROGRAM NAMES ninja ninja-build REQUIRED)
    endif()
    if(NOT DEFINED CMAKE_CXX_COMPILER)
        find_program(CMAKE_CXX_COMPILER NAMES clang++ REQUIRED)
    endif()
    if(NOT DEFINED CMAKE_C_COMPILER)
        find_program(CMAKE_C_COMPILER NAMES clang REQUIRED)
    endif()
endfunction()

function(utils_check_compiler)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
        message(FATAL_ERROR
            "This project requires Clang, but ${CMAKE_CXX_COMPILER_ID} was "
            "selected (${CMAKE_CXX_COMPILER}). Configure a fresh build "
            "directory with -DCMAKE_CXX_COMPILER=clang++.")
    endif()
endfunction()

function(utils_check_clang_tidy)
    find_program(CLANG_TIDY_EXECUTABLE
        NAMES clang-tidy clang-tidy-22 clang-tidy-21 clang-tidy-20
              clang-tidy-19 clang-tidy-18
        DOC "clang-tidy, required for strict Debug builds")
    if(NOT CLANG_TIDY_EXECUTABLE)
        message(FATAL_ERROR
            "clang-tidy is required for Debug builds but was not found. "
            "Install it and add it to PATH, set CLANG_TIDY_EXECUTABLE to its "
            "full path, or configure with -DUTILS_STRICT=OFF.")
    endif()

    execute_process(COMMAND "${CLANG_TIDY_EXECUTABLE}" --version
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "clang-tidy could not run: ${CLANG_TIDY_EXECUTABLE}.")
    endif()
endfunction()

function(utils_check_instrumentation_flags)
    include(CheckCXXSourceCompiles)
    string(JOIN " " CMAKE_REQUIRED_FLAGS ${ARGN})
    set(CMAKE_REQUIRED_LINK_OPTIONS ${ARGN})

    unset(UTILS_INSTRUMENTATION_SUPPORTED CACHE)
    check_cxx_source_compiles("int main() { return 0; }"
        UTILS_INSTRUMENTATION_SUPPORTED)
    if(NOT UTILS_INSTRUMENTATION_SUPPORTED)
        message(FATAL_ERROR
            "${CMAKE_CXX_COMPILER} could not compile and link with: ${ARGN}. "
            "Install the matching sanitizer/coverage runtimes.")
    endif()
endfunction()
