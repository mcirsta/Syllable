# The file is named trident, like another driver, so it has its own directory.
add_kernel_module(sound_trident ac97_codec.c trident.c)
set_target_properties(sound_trident PROPERTIES OUTPUT_NAME trident
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/sound)
