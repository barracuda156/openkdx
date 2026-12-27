cmake_minimum_required(VERSION 3.16)
project(openkdx C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

# GCC's libstdc++ clashes with the system one that Cocoa loads on 10.6.
if(APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	add_link_options(-static-libstdc++ -static-libgcc)
endif()

include(GNUInstallDirs)
find_package(Threads REQUIRED)

option(KDX_BUILD_GUI "Build the Agar GUI" ON)
option(BUILD_TESTING "Build the tests" ON)
if(BUILD_TESTING)
	enable_testing()
endif()

add_subdirectory(core)
if(KDX_BUILD_GUI)
	add_subdirectory(gui/agar)
endif()
