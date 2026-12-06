add_kernel_module(usb_ohci usb-ohci.c)
target_compile_definitions(usb_ohci PRIVATE __ENABLE_DEBUG__)
