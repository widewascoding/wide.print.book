cmake_minimum_required(VERSION 3.21)
project(wide-print-book VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(WIN32)
    enable_language(RC) # .rc files carry the app icon into the .exe files
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network PrintSupport Svg)

add_subdirectory(shell)

# Top-level launcher: wide.print.book.exe in the project root starts build\shell\wide.print.book.shell.exe.
add_executable(wide_print_book WIN32 launcher/main.c assets/app.rc)
target_include_directories(wide_print_book PRIVATE "${CMAKE_SOURCE_DIR}/assets")
set_target_properties(wide_print_book PROPERTIES
    OUTPUT_NAME "wide.print.book"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}")
