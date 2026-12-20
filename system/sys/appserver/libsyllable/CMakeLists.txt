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

# Its strings are resources in the library itself, in the section .aresources,
# as those of the applications are (../../../apps/CMakeLists.txt, which tells
# of CATCOMP and MKRES): catalogs/libsyllable.catalog in English, and
# catalogs/<language>/libsyllable.catalog. It is read when a program asks for
# the strings, and is no part of what is in the memory of every program.
set(catalog_header ${CMAKE_CURRENT_BINARY_DIR}/catalogs/libsyllable.h)
set(resources)
set(resource_files)
file(GLOB catalogs CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    catalogs/libsyllable.cd catalogs/*/libsyllable.cd)
foreach(catalog ${catalogs})
    string(REGEX REPLACE "cd$" "catalog" made ${catalog})
    get_filename_component(directory ${CMAKE_CURRENT_BINARY_DIR}/${catalog} DIRECTORY)
    file(MAKE_DIRECTORY ${directory})
    set(header)
    set(header_option)
    if(catalog STREQUAL "catalogs/libsyllable.cd")
        set(header ${catalog_header})
        set(header_option -h ${header})
    endif()
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${made} ${header}
        COMMAND ${CATCOMP} ${header_option} -o ${CMAKE_CURRENT_BINARY_DIR}/${made}
                ${CMAKE_CURRENT_SOURCE_DIR}/${catalog}
        DEPENDS ${CATCOMP} ${catalog}
        VERBATIM)
    list(APPEND resources ${made}=${CMAKE_CURRENT_BINARY_DIR}/${made})
    list(APPEND resource_files ${CMAKE_CURRENT_BINARY_DIR}/${made})
endforeach()
set(resource_section ${CMAKE_CURRENT_BINARY_DIR}/libsyllable.res)
add_custom_command(OUTPUT ${resource_section}
    COMMAND ${MKRES} ${resource_section} ${resources}
    DEPENDS ${MKRES} ${resource_files}
    VERBATIM)

set(gui_sources
    admindialog.cpp bitmap.cpp button.cpp checkbox.cpp checkmenu.cpp colorrequester.cpp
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
    admin.cpp application.cpp appserverconfig.cpp catalog.cpp circularbuffer.cpp
    clipboard.cpp datetime.cpp event.cpp handler.cpp image.cpp invoker.cpp
    keymap.cpp locale.cpp looper.cpp message.cpp messagefilter.cpp
    messagequeue.cpp messenger.cpp optionparser.cpp regexp.cpp resources.cpp
    settings.cpp shortcutkey.cpp string.cpp thread.cpp variant.cpp)
list(TRANSFORM util_sources PREPEND util/)
set(storage_sources
    attribute.cpp directory.cpp directory_create.cpp file.cpp
    filereference.cpp filereference_info.cpp filereference_rename.cpp
    fsnode.cpp memfile.cpp nodemonitor.cpp operations.cpp path.cpp
    registrar.cpp seekableio.cpp streamableio.cpp symlink.cpp tempfile.cpp
    volumes.cpp)
list(TRANSFORM storage_sources PREPEND storage/)

add_library(syllable SHARED ${gui_sources} ${util_sources} ${storage_sources}
    translation/translator.cpp ${catalog_header} ${resource_section})
set_target_properties(syllable PROPERTIES SOVERSION 8 LINK_DEPENDS ${resource_section})
# admin.h: the requests of the admin service, which is in init/
target_include_directories(syllable PUBLIC include PRIVATE ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../init)
target_link_libraries(syllable PRIVATE m)
target_link_options(syllable PRIVATE -Wl,--no-undefined)
add_custom_command(TARGET syllable POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} --add-section .aresources=${resource_section} $<TARGET_FILE:syllable>
    VERBATIM)

install(TARGETS syllable LIBRARY DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
