# The file is named ata, like another driver, so it has its own directory.
add_kernel_module(disk_ata ata.c ata-drive.c atapi-drive.c ata-io.c ata-probe.c ata-dma.c)
set_target_properties(disk_ata PROPERTIES OUTPUT_NAME ata
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/disk)
target_compile_definitions(disk_ata PRIVATE __ENABLE_DEBUG__)
