#ifndef HW_DISPLAY_BOCHS_VBE_H
#define HW_DISPLAY_BOCHS_VBE_H

/*
 * bochs vesa bios extension interface
 */

#define VBE_DISPI_INDEX_ID              0x0
#define VBE_DISPI_INDEX_XRES            0x1
#define VBE_DISPI_INDEX_YRES            0x2
#define VBE_DISPI_INDEX_BPP             0x3
#define VBE_DISPI_INDEX_ENABLE          0x4
#define VBE_DISPI_INDEX_NB              0xa /* size of vbe_regs[] */

#define VBE_DISPI_ID5                   0xB0C5

#define VBE_DISPI_ENABLED               0x01

/*
 * qemu extension: mmio bar (region 2)
 */

#endif /* HW_DISPLAY_BOCHS_VBE_H */
