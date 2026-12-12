# libsyllable: the C++ library of Syllable's programs: messages, loopers,
# files, and the GUI toolkit that draws through the application server.
# Its own CMake project, built with the GCC for i386-linux-musl through
# the toolchain file that the system's build writes.
#
# For now util/ and storage/ only, as a static library: they compile, and
# a program tests what needs no application server. gui/ and
# translation/ come next, and with them libsyllable.so.8 (open item 105).
cmake_minimum_required(VERSION 3.20)
project(libsyllable CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)

# English only: the header with the numbers of the strings, from the
# catalog (catcomp and the translations are open item 105).
set(catalog_header ${CMAKE_CURRENT_BINARY_DIR}/catalogs/libsyllable.h)
add_custom_command(OUTPUT ${catalog_header}
    COMMAND ${CMAKE_COMMAND} -DCATALOG=${CMAKE_CURRENT_SOURCE_DIR}/catalogs/libsyllable.cd
            -DHEADER=${catalog_header} -P ${CMAKE_CURRENT_SOURCE_DIR}/catalogs/catalog-header.cmake
    DEPENDS catalogs/libsyllable.cd catalogs/catalog-header.cmake
    VERBATIM)

set(util_sources
    application.cpp appserverconfig.cpp catalog.cpp circularbuffer.cpp
    clipboard.cpp datetime.cpp event.cpp handler.cpp image.cpp invoker.cpp
    keymap.cpp locale.cpp looper.cpp message.cpp messagefilter.cpp
    messagequeue.cpp messenger.cpp optionparser.cpp regexp.cpp resources.cpp
    settings.cpp shortcutkey.cpp string.cpp thread.cpp variant.cpp)
list(TRANSFORM util_sources PREPEND util/)
set(storage_sources
    attribute.cpp directory.cpp directory_create.cpp file.cpp
    filereference.cpp filereference_info.cpp filereference_rename.cpp
    fsnode.cpp memfile.cpp nodemonitor.cpp operation_copy.cpp
    operation_delete.cpp operation_move.cpp path.cpp registrar.cpp
    seekableio.cpp streamableio.cpp symlink.cpp tempfile.cpp volumes.cpp)
list(TRANSFORM storage_sources PREPEND storage/)

add_library(syllable STATIC ${util_sources} ${storage_sources} ${catalog_header})
target_include_directories(syllable PUBLIC include PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

install(TARGETS syllable ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
