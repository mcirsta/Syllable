add_kernel_module(ata ata.c ata_port.c ata_probe.c ata_io.c ata_command.c
    ata_drive.c atapi_drive.c atapi.c)
target_compile_definitions(ata PRIVATE __ENABLE_DEBUG__)
