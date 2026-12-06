# The file is named trident, like another driver, so it has its own directory.
add_kernel_module(graphics_trident driver.c)
set_target_properties(graphics_trident PROPERTIES OUTPUT_NAME trident
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/graphics)
