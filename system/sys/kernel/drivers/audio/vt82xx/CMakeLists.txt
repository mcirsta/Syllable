# The file is named vt82xx, like another driver, so it has its own directory.
add_kernel_module(audio_vt82xx audio.c ac97audio.c vt82xx.c)
set_target_properties(audio_vt82xx PROPERTIES OUTPUT_NAME vt82xx
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/audio)
target_include_directories(audio_vt82xx PRIVATE ..)
