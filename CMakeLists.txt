cmake_minimum_required(VERSION 3.15)

project(sp0re)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(SP0RE_ARCH "cm0" CACHE STRING "Target architecture")
set(SP0RE_ARCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/arch/${SP0RE_ARCH}")

if (IS_DIRECTORY "${SP0RE_ARCH_DIR}")
    message(STATUS "Building sp0re for target architecture \"${SP0RE_ARCH}\"")
else()
    message(FATAL_ERROR "Invalid sp0re target architecture \"${SP0RE_ARCH}\"")
endif()

file(GLOB SP0RE_ARCH_SOURCES "${SP0RE_ARCH_DIR}/*.c")

add_library(sp0re STATIC
    ${SP0RE_ARCH_SOURCES}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/sp0re.c
)

target_include_directories(sp0re PUBLIC
    ${SP0RE_ARCH_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(sp0re PUBLIC
    sp0re_config
)
