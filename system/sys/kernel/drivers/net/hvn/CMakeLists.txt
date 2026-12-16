add_kernel_module(hvn if_hvn.c)
target_include_directories(hvn PRIVATE ../../bus/vmbus)
