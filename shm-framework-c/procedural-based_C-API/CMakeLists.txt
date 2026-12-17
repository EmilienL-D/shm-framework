cmake_minimum_required(VERSION 3.10)

project(shm_framework C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W3)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

# All executables are placed in the same directory (build/bin).
set(BIN_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${BIN_DIRECTORY})

foreach(CONFIG DEBUG RELEASE MINSIZEREL RELWITHDEBINFO)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CONFIG} ${BIN_DIRECTORY})
endforeach()

# Shared memory library, used by main and by every program.
set(SOURCES_DIRECTORY ${CMAKE_SOURCE_DIR}/content/sources)

add_library(shm STATIC
    ${SOURCES_DIRECTORY}/shm/shm_config.c
    ${SOURCES_DIRECTORY}/shm/shm_manager.c
)

target_include_directories(shm PUBLIC ${SOURCES_DIRECTORY})

# Needed by shm_open and the lock on some Linux systems.
find_package(Threads REQUIRED)
target_link_libraries(shm PUBLIC Threads::Threads)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(shm PUBLIC rt)
endif()

# Programs (each name must match a line of links.txt).
foreach(PROGRAM prog_1 prog_2 prog_3)
    add_executable(main_${PROGRAM}
        ${SOURCES_DIRECTORY}/${PROGRAM}/main_${PROGRAM}.c
        ${SOURCES_DIRECTORY}/${PROGRAM}/${PROGRAM}_to_shm_header.c
    )

    target_link_libraries(main_${PROGRAM} shm)
endforeach()

# Central manager.
add_executable(main main.c)

target_link_libraries(main shm)

target_compile_definitions(main PRIVATE
    ROOT_DIRECTORY="${CMAKE_SOURCE_DIR}"
    BIN_DIRECTORY="$<TARGET_FILE_DIR:main>"
)
