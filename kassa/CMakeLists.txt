cmake_minimum_required(VERSION 3.16)
project(kassa LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

add_executable(kassa
  main.cpp
  MainWindow.cpp
  MainWindow.h
)
target_link_libraries(kassa PRIVATE Qt6::Widgets Qt6::Network)
