add_kernel_module(scsi scsi.c scsi_common.c scsi_generic.c scsi_disk.c
    scsi_cdrom.c)
target_compile_definitions(scsi PRIVATE __ENABLE_DEBUG__)
target_include_directories(scsi PRIVATE .)
