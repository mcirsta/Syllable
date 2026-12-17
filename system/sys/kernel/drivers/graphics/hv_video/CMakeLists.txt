add_kernel_module(hv_video hv_video.c)
target_include_directories(hv_video PRIVATE ../../bus/vmbus)
