# The applications: programs with windows, linked with libsyllable.so.8.
# Their own CMake project, built as the application server is.
#
# A program's icon and its strings are resources in the program itself, in
# the section .aresources, which os::Resources reads. CATCOMP and MKRES are
# the tools of the build host that make them (utils/catalog/catcomp.cpp,
# utils/rescopy/mkres.cpp).
cmake_minimum_required(VERSION 3.20)
project(apps C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)
# position-independent programs, as the system's other dynamic ones
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(CheckPIESupported)
check_pie_supported()

find_library(SYLLABLE_LIBRARY syllable REQUIRED)
find_path(SYLLABLE_INCLUDE util/looper.h REQUIRED)

# add_app(name dir SOURCES file... [ICON file] [PICTURES file...]
# [DESKTOP file] [DOCK_PLUGIN]) builds the program in dir. Its strings are
# resources/<name>.cd in English, whose header it includes as
# "resources/<name>.h", and resources/<language>/<name>.cd. ICON is its icon,
# of 48 by 48 pixels; PICTURES are resources under their own names. DESKTOP
# is the .desktop file that puts it in the menu of the dock, as on Linux.
# With DOCK_PLUGIN it is a plugin of the dock, lib/syllable/dock/<name>.so.
function(add_app name dir)
    cmake_parse_arguments(APP "DOCK_PLUGIN" "ICON;DESKTOP" "SOURCES;PICTURES" ${ARGN})
    set(source ${CMAKE_CURRENT_SOURCE_DIR}/${dir})
    set(build ${CMAKE_CURRENT_BINARY_DIR}/${dir})
    list(TRANSFORM APP_SOURCES PREPEND ${source}/)
    set(resources)
    set(resource_files)
    if(APP_ICON)
        list(APPEND resources icon48x48.png=${source}/${APP_ICON})
        list(APPEND resource_files ${source}/${APP_ICON})
    endif()
    foreach(picture ${APP_PICTURES})
        list(APPEND resources ${picture}=${source}/${picture})
        list(APPEND resource_files ${source}/${picture})
    endforeach()
    file(GLOB catalogs CONFIGURE_DEPENDS RELATIVE ${source}/resources
        ${source}/resources/${name}.cd ${source}/resources/*/${name}.cd)
    foreach(catalog ${catalogs})
        string(REGEX REPLACE "cd$" "catalog" made ${catalog})
        get_filename_component(directory ${build}/resources/${catalog} DIRECTORY)
        file(MAKE_DIRECTORY ${directory})
        set(header)
        set(header_option)
        if(catalog STREQUAL "${name}.cd")
            set(header ${build}/resources/${name}.h)
            set(header_option -h ${header})
        endif()
        add_custom_command(OUTPUT ${build}/resources/${made} ${header}
            COMMAND ${CATCOMP} ${header_option} -o ${build}/resources/${made} ${source}/resources/${catalog}
            DEPENDS ${CATCOMP} ${source}/resources/${catalog}
            VERBATIM)
        list(APPEND resources ${made}=${build}/resources/${made})
        list(APPEND resource_files ${build}/resources/${made} ${header})
    endforeach()
    add_custom_command(OUTPUT ${build}/${name}.res
        COMMAND ${MKRES} ${build}/${name}.res ${resources}
        DEPENDS ${MKRES} ${resource_files}
        VERBATIM)
    if(APP_DOCK_PLUGIN)
        add_library(${name} MODULE ${APP_SOURCES} ${build}/${name}.res)
        set_target_properties(${name} PROPERTIES PREFIX "")
        target_link_options(${name} PRIVATE -Wl,--no-undefined)
    else()
        add_executable(${name} ${APP_SOURCES} ${build}/${name}.res)
    endif()
    target_compile_options(${name} PRIVATE -Wall)
    target_include_directories(${name} PRIVATE ${build} ${SYLLABLE_INCLUDE})
    target_link_libraries(${name} PRIVATE ${SYLLABLE_LIBRARY})
    # the directory of the sources has a place of its own here, with a name
    # that may be the program's
    set_target_properties(${name} PROPERTIES LINK_DEPENDS ${build}/${name}.res
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bin)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} --add-section .aresources=${build}/${name}.res $<TARGET_FILE:${name}>
        VERBATIM)
    install(TARGETS ${name} RUNTIME DESTINATION bin LIBRARY DESTINATION lib/syllable/dock)
    if(APP_DESKTOP)
        install(FILES ${source}/${APP_DESKTOP} DESTINATION share/applications)
    endif()
endfunction()

if(PLAYER_DIR)
    add_app(mediaplayer media/mediaplayer SOURCES MediaPlayer.cpp main.cpp ICON images/icon48x48.png
        DESKTOP MediaPlayer.desktop)
    set_target_properties(mediaplayer PROPERTIES OUTPUT_NAME MediaPlayer)
    target_include_directories(mediaplayer PRIVATE ../sys/include)
    target_link_libraries(mediaplayer PRIVATE ${PLAYER_DIR}/libvideoview.so.1
        ${PLAYER_DIR}/libplayback.so.1 ${PLAYER_DIR}/../audio/libaudio.so.1)
endif()
add_app(NightCourier other/nightcourier SOURCES main.cpp ICON icon48x48.png
    DESKTOP NightCourier.desktop)
add_app(aclock utils/aclock SOURCES main.cpp gui/clockview.cpp ICON icon48x48.png
    DESKTOP aclock.desktop)
add_app(aterm utils/aterm SOURCES main.cpp pty.cpp tview.cpp settings.cpp swindow.cpp
    ICON icon48x48.png DESKTOP aterm.desktop)
add_app(AView utils/aview SOURCES main.cpp appwindow.cpp iview.cpp ICON icons/icon48x48.png
    PICTURES icons/fileopen.png icons/first.png icons/previous.png icons/next.png icons/last.png
    DESKTOP AView.desktop)
add_app(aedit utils/aedit SOURCES main.cpp appwindow.cpp buffer.cpp editview.cpp mytabview.cpp icons.cpp
    dialog.cpp aboutdialog.cpp finddialog.cpp gotodialog.cpp replacedialog.cpp ICON pixmaps/icon48x48.png
    PICTURES pixmaps/about.png pixmaps/stock_close_16.png pixmaps/stock_copy_16.png pixmaps/stock_copy_24.png
    pixmaps/stock_cut_16.png pixmaps/stock_cut_24.png pixmaps/stock_exit_16.png pixmaps/stock_font_16.png
    pixmaps/stock_jump_to_16.png pixmaps/stock_left_arrow_16.png pixmaps/stock_new_16.png pixmaps/stock_new_24.png
    pixmaps/stock_open_16.png pixmaps/stock_open_24.png pixmaps/stock_paste_16.png pixmaps/stock_paste_24.png
    pixmaps/stock_redo_16.png pixmaps/stock_redo_24.png pixmaps/stock_right_arrow_16.png pixmaps/stock_save_16.png
    pixmaps/stock_save_24.png pixmaps/stock_save_as_16.png pixmaps/stock_search_16.png pixmaps/stock_search_24.png
    pixmaps/stock_search_replace_16.png pixmaps/stock_select_all_16.png pixmaps/stock_undo_16.png
    pixmaps/stock_undo_24.png
    DESKTOP aedit.desktop)
add_app(Settings utils/settings SOURCES main.cpp mainwindow.cpp page.cpp appearance.cpp datetime.cpp desktop.cpp dock.cpp
    filetypes.cpp font.cpp keyboard.cpp language.cpp mouse.cpp network.cpp screen.cpp users.cpp ICON ../../../other/icons/settings.png
    PICTURES icons/appearance.png icons/datetime.png icons/desktop.png icons/dock.png icons/filetypes.png icons/font.png icons/keyboard.png
    icons/language.png icons/mouse.png icons/network.png icons/screen.png icons/users.png timezone.png flags/da.png flags/de.png flags/en.png flags/es.png flags/fr.png flags/hu.png
    flags/nl.png flags/pl.png flags/pt-br.png flags/sv.png
    DESKTOP Settings.desktop)
# the file with the settings of the network cards, which ifup and the admin
# service use too
set(init ${CMAKE_CURRENT_SOURCE_DIR}/../sys/init)
target_sources(Settings PRIVATE ${init}/interfaces.c ${init}/files.c)
target_include_directories(Settings PRIVATE ${init})
add_app(SysInfo utils/slbmgr SOURCES main.cpp panel.cpp sysinfopanel.cpp drivespanel.cpp devicespanel.cpp
    processpanel.cpp performancepanel.cpp meter.cpp ICON icons/icon48x48.png PICTURES icons/icon24x24.png
    DESKTOP SysInfo.desktop)
add_app(dlogin utils/dlogin SOURCES main.cpp application.cpp mainwindow.cpp loginview.cpp
    loginimageview.cpp shutdown.cpp keymap.cpp appsettings.cpp
    PICTURES images/background.png images/default.png)
add_app(desktop desktop/desktop SOURCES main.cpp application.cpp desktop.cpp)
add_app(FileBrowser desktop/file_browser SOURCES main.cpp application.cpp mainwindow.cpp
    ICON icon48x48.png PICTURES back.png breaker.png home.png reload.png up.png view.png DESKTOP FileBrowser.desktop)
add_app(Dock desktop/dock SOURCES Dock.cpp DockMenu.cpp
    PICTURES Syllable.png logout.png window.png folder.png)
add_app(Clock desktop/dock_plugins/clock DOCK_PLUGIN
    SOURCES Clock.cpp Settings.cpp colorbutton.cpp ICON icon48x48.png)
