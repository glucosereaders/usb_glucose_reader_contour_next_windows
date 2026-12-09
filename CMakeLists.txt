cmake_minimum_required(VERSION 3.22)
project(read_data_from_contour_next_hid)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)



include(FetchContent)

FetchContent_Declare(
        argh
        GIT_REPOSITORY https://github.com/adishavit/argh.git
        GIT_TAG        master
)

# Disable argh's own tests and examples so they don't clutter your build
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

# Download and make the 'argh' target available
FetchContent_MakeAvailable(argh)


add_executable(read_data_from_contour_next_hid main.cpp
        astm.h
)

target_include_directories(read_data_from_contour_next_hid PRIVATE "${argh_INCLUDE_DIR}")

# Link Win32 libraries
# user32: Standard Windows User API
# hid: Human Interface Device API
# setupapi: Device setup and enumeration API
target_link_libraries(read_data_from_contour_next_hid PRIVATE
        user32
        hid
        setupapi
        argh
)

# Encoding set to Unicode is standard for modern Windows Apps
add_compile_definitions(UNICODE _UNICODE)