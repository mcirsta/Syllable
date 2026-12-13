#ifndef __F_INC_IOAPIC_H__
#define __F_INC_IOAPIC_H__

/* The I/O APIC (kernel/ioapic.c), for irq.c */

bool init_ioapic( uint32 nEnabled );
bool ioapic_has_pin( int nIrqNum );
void ioapic_mask_irq( int nIrqNum, bool bMask );
int ioapic_set_mode( int nIrqNum, uint32 nMode );
int ioapic_gsi_to_irq( int nGsi );

#endif /* __F_INC_IOAPIC_H__ */
