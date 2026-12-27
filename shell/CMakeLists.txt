# WIN32: GUI-subsystem executable, so Windows never opens a console (command prompt) window
# alongside the app. --smoke output still reaches a redirected stdout (pipes/scripts).
add_executable(wide_print_book_shell WIN32
    icons.qrc
    ../assets/app.rc
    src/main.cpp
    src/theme.h
    src/theme.cpp
    src/rpcclient.h
    src/rpcclient.cpp
    src/hostprocess.h
    src/hostprocess.cpp
    src/mainwindow.h
    src/mainwindow.cpp
    src/bookpages.h
    src/bookpages.cpp
    src/printplan.h
    src/printplan.cpp
    src/printassistant.h
    src/printassistant.cpp
)

target_link_libraries(wide_print_book_shell PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Svg)
target_include_directories(wide_print_book_shell PRIVATE "${CMAKE_SOURCE_DIR}/assets") # for assets/app.rc ("app.ico")
# Source files are UTF-8 (with or without BOM) and string literals carry characters such as — · …
target_compile_options(wide_print_book_shell PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
set_target_properties(wide_print_book_shell PROPERTIES
    OUTPUT_NAME "wide.print.book.shell"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
