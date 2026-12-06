add_kernel_module(usb_uhci usb-uhci.c)
target_compile_definitions(usb_uhci PRIVATE __ENABLE_DEBUG__)
