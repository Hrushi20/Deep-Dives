cmake_minimum_required(VERSION 3.28)
project(event_loop LANGUAGES CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(event_loop_demo
    src/main.cpp
    src/scheduler.cpp
    src/context_switch.S
)

target_sources(event_loop_demo
    PUBLIC
        FILE_SET CXX_MODULES FILES
            src/context.cppm
            src/coroutine.cppm
            src/scheduler.cppm
            src/event_loop.cppm
)

target_compile_options(event_loop_demo PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic -g>
)
