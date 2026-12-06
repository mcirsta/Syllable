add_kernel_module(hda audio.c hda_codec.c hda.c)
target_include_directories(hda PRIVATE ..)
