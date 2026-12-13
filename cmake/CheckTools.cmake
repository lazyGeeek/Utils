# Checks that the required tools exist, and stops with a clear message if not.

# Finds Ninja and Clang. Call before project().
function(check_build_tools)
    if(CMAKE_GENERATOR MATCHES "^Ninja")
        find_program(CMAKE_MAKE_PROGRAM NAMES ninja ninja-build REQUIRED
            DOC "Ninja is required by the selected generator")
    endif()

    if(NOT DEFINED CMAKE_CXX_COMPILER)
        find_program(CMAKE_CXX_COMPILER NAMES clang++ REQUIRED
            DOC "Clang C++ compiler")
    endif()
endfunction()

# Checks that the detected compiler is Clang. Call after project().
function(check_compiler)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
        message(FATAL_ERROR
            "This project requires Clang, but ${CMAKE_CXX_COMPILER_ID} was "
            "selected (${CMAKE_CXX_COMPILER}). Configure a fresh build "
            "directory with -DCMAKE_CXX_COMPILER=clang++.")
    endif()
endfunction()

# Finds clang-tidy, stores its path in CLANG_TIDY_EXECUTABLE and checks it runs.
function(check_clang_tidy)
    find_program(CLANG_TIDY_EXECUTABLE
        NAMES clang-tidy clang-tidy-22 clang-tidy-21 clang-tidy-20
              clang-tidy-19 clang-tidy-18
        DOC "clang-tidy, required for Debug builds")
    if(NOT CLANG_TIDY_EXECUTABLE)
        message(FATAL_ERROR
            "clang-tidy is required for Debug builds but was not found. "
            "Install it and add it to PATH, or set CLANG_TIDY_EXECUTABLE to "
            "its full path.")
    endif()

    execute_process(COMMAND "${CLANG_TIDY_EXECUTABLE}" --version
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR
            "clang-tidy could not run: ${CLANG_TIDY_EXECUTABLE}.")
    endif()
endfunction()

# Checks that a program can be compiled and linked with the given flags. This
# reports missing sanitizer or coverage runtimes before the build starts.
function(check_instrumentation_flags)
    include(CheckCXXSourceCompiles)
    string(JOIN " " CMAKE_REQUIRED_FLAGS ${ARGN})
    set(CMAKE_REQUIRED_LINK_OPTIONS ${ARGN})

    # Forget the previous result: the flags or the toolchain may have changed.
    unset(INSTRUMENTATION_SUPPORTED CACHE)
    check_cxx_source_compiles("int main() { return 0; }"
        INSTRUMENTATION_SUPPORTED)
    if(NOT INSTRUMENTATION_SUPPORTED)
        message(FATAL_ERROR
            "${CMAKE_CXX_COMPILER} could not compile and link with: ${ARGN}. "
            "Install the matching sanitizer/coverage runtimes.")
    endif()
endfunction()
