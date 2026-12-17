add_kernel_module(hvs hvs.c)
target_include_directories(hvs PRIVATE ../../bus/vmbus)
