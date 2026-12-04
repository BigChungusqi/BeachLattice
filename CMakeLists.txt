cmake_minimum_required(VERSION 3.16)
project(BeachLattice LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ortiz-software-renderer expects these math constants; inject instead of patching upstream.
add_compile_definitions(M_PI=3.14159265358979323846 M_1_PIf32=0.31830988618379067154)
add_compile_options(-fopenmp -ffast-math)
add_link_options(-fopenmp -municode)
if(MINGW)
    link_libraries(ws2_32 comctl32 shell32 ole32)
endif()

set(ORTH_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ortiz-software-renderer)

add_executable(BeachLattice WIN32
    src/winmain.cpp
    src/app.cpp
    src/bl_types.cpp
    src/texparser.cpp
    src/modelparser.cpp
    src/render3d.cpp
    ${ORTH_DIR}/src/rasterizer.cpp
)

target_include_directories(BeachLattice PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ortiz_compat
    ${ORTH_DIR}/include
    ${ORTH_DIR}/libs
)
target_compile_options(BeachLattice PRIVATE -Wno-return-type)
