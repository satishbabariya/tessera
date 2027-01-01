cmake_minimum_required(VERSION 3.25)
project(ShoppingList CXX)
set(CMAKE_CXX_STANDARD 20)
# Tessera has the static C++ runtime on Windows, and a program can only have one
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# If Tessera is not installed where CMake looks, pass -DCMAKE_PREFIX_PATH=/where/it/is
find_package(Tessera 1.0 REQUIRED)

add_executable(shopping-list shopping-list.cpp)
target_link_libraries(shopping-list PRIVATE Tessera::ObjectStore Tessera::Sync)
