add_kernel_module(usb_ehci hcd.c ehci.c gcc34_memcpy.c)
target_compile_definitions(usb_ehci PRIVATE __ENABLE_DEBUG__)
