add_kernel_module(tun tun_if.c tun_dev.c)
target_compile_definitions(tun PRIVATE __ENABLE_DEBUG__)
