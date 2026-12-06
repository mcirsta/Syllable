# The file is named via, like another driver, so it has its own directory.
add_kernel_module(net_via via.c)
set_target_properties(net_via PROPERTIES OUTPUT_NAME via
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/net)
