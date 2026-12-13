# Puts binaries in bin/<arch>/<os>/<config>, for example bin/x86_64/linux/Debug.
# Test and instrumented builds get a suffix, so that presets don't overwrite each
# other's files.

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
string(TOLOWER "${CMAKE_SYSTEM_NAME}" os)

set(output_dir "${CMAKE_SOURCE_DIR}/bin/${arch}/${os}/$<CONFIG>")
if(ENABLE_ASAN) # ASan and UBSan
    string(APPEND output_dir "-asan")
endif()
if(ENABLE_TSAN)
    string(APPEND output_dir "-tsan")
endif()
if(ENABLE_COVERAGE)
    string(APPEND output_dir "-coverage")
endif()
if(BUILD_TESTING AND NOT (ENABLE_ASAN OR ENABLE_TSAN
        OR ENABLE_COVERAGE))
    string(APPEND output_dir "-tests")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${output_dir}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${output_dir}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${output_dir}")
