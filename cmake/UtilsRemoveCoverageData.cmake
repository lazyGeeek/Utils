# Usage: cmake -DDIRECTORY=<dir> -P UtilsRemoveCoverageData.cmake

file(GLOB_RECURSE files "${DIRECTORY}/*.gcda")
if(files)
    file(REMOVE ${files})
endif()
