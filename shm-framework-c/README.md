# auto-pos-3
Auto-positioning of an optical fiber

# Build
Requires a C compiler and CMake (Linux, macOS and Windows).

    cmake -S . -B build
    cmake --build build --config Release

# Run
All executables are placed in `build/bin`.

    ./build/bin/main            (Windows: build\bin\main.exe)

# Programs
The programs launched by `main` are listed in `links.txt` (one executable name per line, without extension).

# First program
./content/sources/prog_1/main_prog_1.c

# Second program
./content/sources/prog_2/main_prog_2.c

# Third program
./content/sources/prog_3/main_prog_3.c
