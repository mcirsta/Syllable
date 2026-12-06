# The file is named usb, like the USB bus driver, so it has its own directory.
add_kernel_module(usb_disk scsi_convert.c transport.c protocol.c jumpshot.c
    usb_disk.c)
set_target_properties(usb_disk PROPERTIES OUTPUT_NAME usb
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/disk)
