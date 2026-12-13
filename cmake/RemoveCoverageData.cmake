# Script that deletes the coverage data (.gcda files) under DIRECTORY.
# Usage: cmake -DDIRECTORY=<dir> -P RemoveCoverageData.cmake

file(GLOB_RECURSE files "${DIRECTORY}/*.gcda")
if(files)
    file(REMOVE ${files})
endif()
