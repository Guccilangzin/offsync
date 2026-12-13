cmake_minimum_required(VERSION 3.16)
project(offsync VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(offsync
    src/main.cpp
    src/json_lite.cpp
    src/profile.cpp
    src/win_process.cpp
    src/scanner.cpp
    src/net_monitor.cpp
    src/ct_codec.cpp
    src/exporters.cpp
)

target_include_directories(offsync PRIVATE include)

if(MSVC)
    target_compile_options(offsync PRIVATE /W4 /WX)
else()
    target_compile_options(offsync PRIVATE -Wall -Wextra -Werror)
endif()

target_link_libraries(offsync PRIVATE iphlpapi ws2_32)

add_executable(dummy_target tests/dummy_target.cpp)
if(MSVC)
    target_compile_options(dummy_target PRIVATE /W4 /WX)
else()
    target_compile_options(dummy_target PRIVATE -Wall -Wextra -Werror)
endif()
target_link_libraries(dummy_target PRIVATE ws2_32)
