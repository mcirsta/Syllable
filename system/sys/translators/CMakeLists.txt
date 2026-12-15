# The translators: plugins that libsyllable loads with dlopen() to read and
# write pictures, lib/syllable/translators/<format>. Their own CMake
# project, built as the application server is, and linked with
# libsyllable.so.8. Only PNG so far, which the programs' icons are.
cmake_minimum_required(VERSION 3.20)
project(translators C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)

find_package(PNG REQUIRED)
find_library(SYLLABLE_LIBRARY syllable REQUIRED)
find_path(SYLLABLE_INCLUDE util/looper.h REQUIRED)

function(add_translator name)
    cmake_parse_arguments(TRANSLATOR "" "" "SOURCES;LIBRARIES" ${ARGN})
    add_library(${name} MODULE ${TRANSLATOR_SOURCES})
    set_target_properties(${name} PROPERTIES PREFIX "" SUFFIX "")
    target_compile_options(${name} PRIVATE -Wall)
    target_include_directories(${name} PRIVATE ${SYLLABLE_INCLUDE})
    target_link_libraries(${name} PRIVATE ${SYLLABLE_LIBRARY} ${TRANSLATOR_LIBRARIES})
    target_link_options(${name} PRIVATE -Wl,--no-undefined)
    install(TARGETS ${name} LIBRARY DESTINATION lib/syllable/translators)
endfunction()

add_translator(png SOURCES png/pngtrans.cpp LIBRARIES PNG::PNG)
