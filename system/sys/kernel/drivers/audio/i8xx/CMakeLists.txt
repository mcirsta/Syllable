add_kernel_module(i8xx audio.c ac97audio.c i8xx.c)
target_include_directories(i8xx PRIVATE ..)
