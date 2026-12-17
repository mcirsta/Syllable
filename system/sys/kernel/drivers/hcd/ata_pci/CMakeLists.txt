add_kernel_module(ata_pci ata_pci.c ata_via.c ata_intel.c ata_sis.c ata_amd.c)
target_compile_definitions(ata_pci PRIVATE __ENABLE_DEBUG__)
target_include_directories(ata_pci PRIVATE ../../bus/ata)
target_include_directories(ata_pci PRIVATE ../../bus/vmbus)
