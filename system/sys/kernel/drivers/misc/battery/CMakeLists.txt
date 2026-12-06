add_kernel_module(battery battery.c)
target_include_directories(battery PRIVATE ../../bus/acpi/include)
