# The registrar: a server beside the application server that knows the types
# of files, with their icons and the programs that open them, and the
# applications, which each have a .desktop file in /usr/share/applications.
# Programs reach it through libsyllable's RegistrarManager. Its own CMake
# project, built as the application server is.
cmake_minimum_required(VERSION 3.20)
project(registrar CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(CheckPIESupported)
check_pie_supported()

find_library(SYLLABLE_LIBRARY syllable REQUIRED)
find_path(SYLLABLE_INCLUDE util/looper.h REQUIRED)
get_filename_component(libs_dir ${SYLLABLE_LIBRARY} DIRECTORY)

add_executable(registrar registrar.cpp)
target_compile_options(registrar PRIVATE -Wall)
target_include_directories(registrar PRIVATE ${SYLLABLE_INCLUDE})
target_link_libraries(registrar PRIVATE ${SYLLABLE_LIBRARY})
target_link_options(registrar PRIVATE -Wl,-rpath-link,${libs_dir})
install(TARGETS registrar RUNTIME DESTINATION bin)
