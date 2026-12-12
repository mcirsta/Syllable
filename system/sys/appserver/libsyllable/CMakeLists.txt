# libsyllable: the C++ library of Syllable's programs: messages, loopers,
# files, and the GUI toolkit that draws through the application server.
# Its own CMake project, built with the GCC for i386-linux-musl through
# the toolchain file that the system's build writes, as libsyllable.so.8:
# no program built for 0.6.7's libsyllable.so.7 is kept working: every
# program is built again, and fixed where it no longer compiles (owner).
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

set(gui_sources
    bitmap.cpp button.cpp checkbox.cpp checkmenu.cpp colorrequester.cpp
    control.cpp desktop.cpp dropdownmenu.cpp filerequester.cpp font.cpp
    frameview.cpp icondirview.cpp iconview.cpp image.cpp imagebutton.cpp
    imageview.cpp inputbox.cpp layoutview.cpp listview.cpp menu.cpp
    popupmenu.cpp progressbar.cpp radiobutton.cpp rect.cpp region.cpp
    requesters.cpp scrollbar.cpp separator.cpp slider.cpp spinner.cpp
    splitter.cpp sprite.cpp statusbar.cpp stdbitmaps.cpp stringview.cpp
    tableview.cpp tabview.cpp textview.cpp toolbar.cpp treeview.cpp view.cpp
    window.cpp
    colorselector/colorselector.cpp colorselector/colorview.cpp
    colorselector/colorwheel.cpp colorselector/gradientview.cpp
    fontrequester/fontrequester.cpp fontrequester/fontrequesterview.cpp)
list(TRANSFORM gui_sources PREPEND gui/)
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

add_library(syllable SHARED ${gui_sources} ${util_sources} ${storage_sources}
    translation/translator.cpp ${catalog_header})
set_target_properties(syllable PROPERTIES SOVERSION 8)
target_include_directories(syllable PUBLIC include PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(syllable PRIVATE m)
target_link_options(syllable PRIVATE -Wl,--no-undefined)

install(TARGETS syllable LIBRARY DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
