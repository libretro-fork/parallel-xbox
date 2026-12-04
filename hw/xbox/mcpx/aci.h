/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HW_XBOX_MCPX_ACI_H
#define HW_XBOX_MCPX_ACI_H

#include "hw/pci/pci.h"

void mcpx_aci_attach_apu(PCIDevice *aci, PCIDevice *apu);
/* Timer/emulation owner only. Deadlines are logical source-frame times. */
void mcpx_aci_service(PCIDevice *aci, int64_t deadline_ns);

#endif
