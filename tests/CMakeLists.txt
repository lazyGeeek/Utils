include(FetchContent)
include(GoogleTest)

set(INSTALL_GTEST OFF)
set(gtest_force_shared_crt ON)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP OFF
    SYSTEM
    FIND_PACKAGE_ARGS NAMES GTest)
FetchContent_MakeAvailable(googletest)

file(GLOB_RECURSE UTILS_TEST_SOURCES CONFIGURE_DEPENDS "*.cpp")

add_executable(utils_tests ${UTILS_TEST_SOURCES})
target_link_libraries(utils_tests PRIVATE Utils GTest::gtest_main)
utils_set_project_options(utils_tests)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${UTILS_TEST_SOURCES})

gtest_discover_tests(utils_tests
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:utils_tests>"
    DISCOVERY_TIMEOUT 60)
