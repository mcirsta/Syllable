add_kernel_module(pci pci.c pci_acpi_link.c pci_acpi_router.c pci_registers.c)
target_compile_definitions(pci PRIVATE __ENABLE_DEBUG__)
target_compile_options(pci PRIVATE -fno-common)
target_include_directories(pci PRIVATE ../acpi/include)
