add_kernel_module(hv_mouse hv_mouse.c)
target_include_directories(hv_mouse PRIVATE ../../bus/vmbus)
