cmake_minimum_required(VERSION 3.22)
set(IDF_TARGET esp32s3 CACHE STRING "M5Stack StopWatch")
set(PROJECT_VER "1.2.1")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(balancing_ball)

configure_file(LICENSES/NotoSans-OFL-1.1.txt NotoSans-OFL-1.1.txt COPYONLY)
