cmake_minimum_required(VERSION 4.1)
project(read_data_from_contour_next_hid)

set(CMAKE_CXX_STANDARD 20)

#find_library(HID_LIBRARY_PATH NAMES hid)
#
#if(HID_LIBRARY_PATH)
#    message(STATUS "Found hid.lib: ${HID_LIBRARY_PATH}")
#    # Link the found library to your target
#    target_link_libraries(read_data_from_contour_next_hid PRIVATE ${HID_LIBRARY_PATH})
#else()
#    message(FATAL_ERROR "hid.lib not found. Ensure WDK is installed.")
#endif()

add_executable(read_data_from_contour_next_hid main.cpp
        astm.h
)

# Link Win32 libraries
# user32: Standard Windows User API
# hid: Human Interface Device API
# setupapi: Device setup and enumeration API
target_link_libraries(read_data_from_contour_next_hid PRIVATE
        user32
        hid
        setupapi
)

# Encoding set to Unicode is standard for modern Windows Apps
add_compile_definitions(UNICODE _UNICODE)