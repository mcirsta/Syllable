# The file is named nvidia, like another driver, so it has its own directory.
add_kernel_module(graphics_nvidia driver.c)
set_target_properties(graphics_nvidia PROPERTIES OUTPUT_NAME nvidia
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/graphics)
