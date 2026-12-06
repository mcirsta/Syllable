add_kernel_module(acpi_cpu acpi_processor.c acpi_cstate.c acpi_pstate.c)
target_include_directories(acpi_cpu PRIVATE ../../bus/acpi/include)
