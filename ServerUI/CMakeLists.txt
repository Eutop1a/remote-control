cmake_minimum_required(VERSION 3.15)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

qt_add_executable(ServerUI WIN32
    main.cpp
    MainWindow.h
    MainWindow.cpp
    ServerController.h
    ServerController.cpp
)

target_include_directories(ServerUI PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(ServerUI PRIVATE
    Qt6::Widgets
    ws2_32
    user32
    gdi32
    advapi32
)

set_target_properties(ServerUI PROPERTIES WIN32_EXECUTABLE TRUE)
