# The file is named usb_uhci, like another driver, so it has its own directory.
add_kernel_module(usb_uhci_old usb_uhci.c)
set_target_properties(usb_uhci_old PROPERTIES OUTPUT_NAME usb_uhci
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules/old)
