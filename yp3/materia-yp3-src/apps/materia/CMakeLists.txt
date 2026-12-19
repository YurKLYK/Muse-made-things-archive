cmake_minimum_required(VERSION 3.16)
project(yp3_ff7_player C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(yp3ff7_core
    src/fb.c
    src/font.c
    src/player.c
    src/album_art.c
    src/sprite.c
    src/dsp.c
    src/app.c
    src/input.c
)
target_include_directories(yp3ff7_core PUBLIC include)

if(MSVC)
    # Source files and Japanese string literals are UTF-8.  Without
    # /utf-8 MSVC may decode them as the system code page (C4819 and
    # follow-on syntax errors).  The CRT deprecation warnings are
    # disabled only for MSVC; all fopen/sscanf call sites use bounded
    # buffers and checked results, and the portable C API is retained.
    target_compile_options(yp3ff7_core PRIVATE /utf-8 /W4)
    target_compile_definitions(yp3ff7_core PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(yp3ff7_core PUBLIC ole32 windowscodecs)
else()
    target_compile_options(yp3ff7_core PRIVATE -Wall -Wextra -Wpedantic)
    find_package(JPEG)
    find_package(PNG)
    if(JPEG_FOUND)
        target_compile_definitions(yp3ff7_core PUBLIC YP3_HAVE_LIBJPEG=1)
        target_link_libraries(yp3ff7_core PUBLIC JPEG::JPEG)
    endif()
    if(PNG_FOUND)
        target_compile_definitions(yp3ff7_core PUBLIC YP3_HAVE_LIBPNG=1)
        target_link_libraries(yp3ff7_core PUBLIC PNG::PNG)
    endif()
endif()

add_executable(yp3ff7-sim src/main_sim.c)
target_link_libraries(yp3ff7-sim PRIVATE yp3ff7_core)
if(MSVC)
    target_compile_options(yp3ff7-sim PRIVATE /utf-8 /W4)
    target_compile_definitions(yp3ff7-sim PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(WIN32)
    target_link_libraries(yp3ff7-sim PRIVATE user32 gdi32 winmm)
elseif(UNIX)
    find_package(X11 REQUIRED)
    target_link_libraries(yp3ff7-sim PRIVATE X11::X11)
endif()

enable_testing()
add_executable(yp3ff7-tests tests/test_core.c)
target_link_libraries(yp3ff7-tests PRIVATE yp3ff7_core)
if(MSVC)
    target_compile_options(yp3ff7-tests PRIVATE /utf-8 /W4)
    target_compile_definitions(yp3ff7-tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME yp3ff7-core COMMAND yp3ff7-tests)
set_tests_properties(yp3ff7-core PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
