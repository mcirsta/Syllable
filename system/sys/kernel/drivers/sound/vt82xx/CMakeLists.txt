# The file is named vt82xx, like another driver, so it has its own directory.
add_kernel_module(sound_vt82xx ac97_codec.c vt82xx_io.c vt82xx.c)
set_target_properties(sound_vt82xx PROPERTIES OUTPUT_NAME vt82xx
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/sound)
