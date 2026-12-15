# The application server: it has the screen, the keyboard and the mouse,
# and draws every window. Its own CMake project, built with the GCC for
# i386-linux-musl through the toolchain file that the system's build
# writes, as libsyllable is, and linked with libsyllable.so.8 and
# FreeType. Its display driver is a plugin that it loads with dlopen()
# and that uses the server's own classes, so the server gives its symbols
# to the plugins it loads (ENABLE_EXPORTS).
cmake_minimum_required(VERSION 3.20)
project(appserver CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)
# a position-independent program, as the system's other dynamic C++ programs
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(CheckPIESupported)
check_pie_supported()

find_package(Freetype REQUIRED)
find_library(SYLLABLE_LIBRARY syllable REQUIRED)
find_path(SYLLABLE_INCLUDE util/looper.h REQUIRED)

set(server_sources
    bitmap.cpp clipboard.cpp config.cpp crdtrans.cpp ddline.cpp ddmemory.cpp
    ddriver.cpp defaultdecorator.cpp defaultkeymap.cpp desktop.cpp event.cpp
    fontnode.cpp input.cpp keyboard.cpp keymap.cpp layer.cpp render.cpp
    sapplication.cpp server.cpp sfont.cpp sprite.cpp swindow.cpp thread.cpp
    toplayer.cpp windowdecorator.cpp winselect.cpp wndborder.cpp)
list(TRANSFORM server_sources PREPEND server/)

# FreeType needs libpng and zlib, which are beside it and libsyllable
get_filename_component(libs_dir ${SYLLABLE_LIBRARY} DIRECTORY)

add_executable(appserver ${server_sources})
set_target_properties(appserver PROPERTIES ENABLE_EXPORTS ON)
target_compile_definitions(appserver PRIVATE __NO_SCREENSHOT_SUPPORT__=1)
target_compile_options(appserver PRIVATE -Wall)
target_include_directories(appserver PRIVATE ${SYLLABLE_INCLUDE})
target_link_libraries(appserver PRIVATE ${SYLLABLE_LIBRARY} Freetype::Freetype)
target_link_options(appserver PRIVATE -Wl,-rpath-link,${libs_dir})

# The display driver for /dev/graphics/framebuffer, which the server loads
# from lib/appserver/video by the name the device gives, "framebuffer". The
# server's symbols that it uses are found in the server when it is loaded.
add_library(framebuffer MODULE drivers/video/framebuffer/framebuffer.cpp)
set_target_properties(framebuffer PROPERTIES PREFIX "" SUFFIX "")
target_compile_options(framebuffer PRIVATE -Wall)
# the server's headers, which include FreeType's
target_include_directories(framebuffer PRIVATE server ${SYLLABLE_INCLUDE} ${FREETYPE_INCLUDE_DIRS})

install(TARGETS appserver RUNTIME DESTINATION bin)
install(TARGETS framebuffer LIBRARY DESTINATION lib/appserver/video)
