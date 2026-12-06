add_kernel_module(usb usb_hub.c usb.c libusb.c)
target_compile_definitions(usb PRIVATE __ENABLE_DEBUG__)
