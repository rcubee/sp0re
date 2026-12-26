cmake_minimum_required(VERSION 3.15)

project(sp0re_tests)

# GoogleTest requires at least C++17
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/03597a01ee50ed33e9dfd640b249b4be3799d395.zip
)

# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

# Set the sp0re kernel target architecture
set(SP0RE_ARCH "host" CACHE STRING "" FORCE)

# Provide the sp0re kernel target with config
add_library(sp0re_config INTERFACE)
target_include_directories(sp0re_config INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# Build the sp0re kernel target as a static library
add_subdirectory(../ sp0re)

add_executable(tests)

target_sources(tests PRIVATE
    tests.cpp
)

target_link_libraries(tests PRIVATE
    GTest::gtest_main
    sp0re
)

include(GoogleTest)
gtest_discover_tests(tests)
