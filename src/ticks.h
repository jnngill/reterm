/* The BIOS tick counter restarts at midnight, so plain subtraction would turn
 * a short wait into a huge one. SINCE gives the ticks passed either way. */
#ifndef TICKS_H
#define TICKS_H

#define BIOS_TICK_NOW (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define TICKS_DAY 1573040UL
#define SINCE(t) (BIOS_TICK_NOW >= (t) ? BIOS_TICK_NOW - (t) : BIOS_TICK_NOW + TICKS_DAY - (t))

#endif
