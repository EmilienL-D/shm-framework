cmake_minimum_required(VERSION 3.10)

project(shm_framework_oop C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Place the manager and its child programs together.
set(BIN_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${BIN_DIRECTORY})
foreach(CONFIG DEBUG RELEASE MINSIZEREL RELWITHDEBINFO)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CONFIG} ${BIN_DIRECTORY})
endforeach()

if(MSVC)
    add_compile_options(/W3)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

add_library(shm STATIC content/sources/shm/shm.c)
target_include_directories(shm PUBLIC content/sources/shm)

foreach(PROGRAM prog_1 prog_2 prog_3)
    add_executable(main_${PROGRAM}
        content/sources/${PROGRAM}/main_${PROGRAM}.c
    )
    target_link_libraries(main_${PROGRAM} PRIVATE shm)
endforeach()

add_executable(main main.c)
target_link_libraries(main PRIVATE shm)
target_compile_definitions(main PRIVATE
    ROOT_DIRECTORY="${CMAKE_SOURCE_DIR}"
    BIN_DIRECTORY="${BIN_DIRECTORY}"
)

if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(shm PUBLIC Threads::Threads)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(shm PUBLIC rt)
    endif()
endif()

enable_testing()
add_executable(test_shm tests/test_shm.c)
target_link_libraries(test_shm PRIVATE shm)
add_test(NAME shm_api COMMAND test_shm)
