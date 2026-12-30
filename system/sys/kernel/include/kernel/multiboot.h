#ifndef __F_KERNEL_MULTIBOOT_H__
#define __F_KERNEL_MULTIBOOT_H__

#include <kernel/types.h>

typedef struct
{
    /* the memory used goes from bytes 'mod_start' to 'mod_end-1' inclusive */
    char*	  bm_pStart;
    char*	  bm_pEnd;

    /* Module command line */
    const char*   bm_pzModuleArgs;

    /* padding to take it to 16 bytes (must be zero) */
    uint32	  bm_pad;
} MBBootModule_s;


/*
 *  INT-15, AX=E820 style "AddressRangeDescriptor"
 *  ...with a "size" parameter on the front which is the structure size - 4,
 *  pointing to the next one, up until the full buffer length of the memory
 *  map has been reached.
 */

typedef struct
{
    uint32 mm_nSize;
    uint64 mm_nBaseAddr;
    uint64 mm_nLength;
    uint32 mm_nType;

      /* unspecified optional padding... */
} MBMemoryMapEntry_s;

/* usable memory "Type", all others are reserved.  */
#define MB_MM_MEMORY	1
#define MB_MM_RESERVED	2
#define MB_MM_ACPI_DATA	3
#define MB_MM_ACPI_NVS	4

/*
 *  MultiBoot Info description
 *
 *  This is the struct passed to the boot image.  This is done by placing
 *  its address in the EBX register.
 */

typedef struct
{
    /* MultiBoot info version number */
    uint32 		mbh_nFlags;
 
    /* Available memory from BIOS */
    uint32 		mem_lower;
    uint32 		mem_upper;

    /* "root" partition */
    uint32		mbh_nBootDevice;

    /* Kernel command line */
    const char* 	mbh_pzKernelParams;

    /* Boot-Module list */
    uint32 		mbh_nModuleCount;
    MBBootModule_s*	mbh_psFirstModule;

	      /* (ELF) Kernel section header table */
    uint32 num;
    uint32 size;
    uint32 addr;
    uint32 shndx;

    /* Memory Mapping buffer */
    uint32 mbh_nMemoryMapLength;
    uint32 mbh_nMemoryMapAddr;

    /* Not used: drives, configuration table, name of the boot loader, APM
     * table and VBE information */
    uint32 mbh_anNotUsed[9];

    /* The screen as the boot loader left it (MB_INFO_FRAMEBUFFER). The
     * boot loaders have the colours two bytes after the type, where the
     * Multiboot specification's table has them right after it. */
    uint64 mbh_nFbAddr;
    uint32 mbh_nFbPitch;
    uint32 mbh_nFbWidth;
    uint32 mbh_nFbHeight;
    uint8  mbh_nFbBpp;
    uint8  mbh_nFbType;
    uint8  mbh_anFbPad[2];
    uint8  mbh_nFbRedPos;
    uint8  mbh_nFbRedSize;
    uint8  mbh_nFbGreenPos;
    uint8  mbh_nFbGreenSize;
    uint8  mbh_nFbBluePos;
    uint8  mbh_nFbBlueSize;
} MultiBootHeader_s;

/* The screen that the boot loader set up in a graphics mode, for a console
 * before any graphics driver runs: its pixels are bf_nBpp bits each, at
 * the physical address bf_nAddress, bf_nPitch bytes a line, and a colour's
 * part of a pixel is bf_n*Size bits from bit bf_n*Pos. */
typedef struct
{
    uint32 bf_nAddress;
    uint32 bf_nPitch;
    uint32 bf_nWidth;
    uint32 bf_nHeight;
    uint8  bf_nBpp;
    uint8  bf_nRedPos;
    uint8  bf_nRedSize;
    uint8  bf_nGreenPos;
    uint8  bf_nGreenSize;
    uint8  bf_nBluePos;
    uint8  bf_nBlueSize;
} BootFramebuffer_s;

/* -ENODEV when the boot loader left no such screen */
status_t get_boot_framebuffer( BootFramebuffer_s* psInfo );
void extend_boot_framebuffer( uint32 nBase, uint32 nSize );

/*
 *  Flags to be set in the 'flags' parameter above
 */


#define MB_INFO_MEMORY          0x1 /* is there basic lower/upper memory information? */
#define MB_INFO_BOOTDEV         0x2 /* is there a boot device set? */
#define MB_INFO_CMDLINE         0x4 /* is the command-line defined? */
#define MB_INFO_MODS            0x8 /* are there modules to do something with? */

/* These next two are mutually exclusive */

#define MB_INFO_AOUT_SYMS       0x10 /* is there a symbol table loaded? */
#define MB_INFO_ELF_SHDR        0x20 /* is there an ELF section header table? */
#define MB_INFO_MEM_MAP         0x40 /* is there a full memory map? */
#define MB_INFO_FRAMEBUFFER     0x1000 /* is the screen described? */

#define MB_FB_TYPE_RGB		1	/* mbh_nFbType: pixels of red, green and blue */

/*
 *  The following value must be present in the EAX register.
 */

#define MULTIBOOT_VALID         0x2BADB002

#endif /* __F_KERNEL_MULTIBOOT_H__ */
