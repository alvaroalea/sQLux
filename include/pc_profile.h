#pragma once

#include <stdint.h>

/* Per-address cycle profiler, driven by the MCP bridge. */

#define PC_PROFILE_SLOTS 0x80000 /* one slot per even address below 1 MiB */

extern uint32_t *pc_profile_counts; /* NULL while the profiler is off */

int pc_profile_start(uint32_t lib_lo, uint32_t lib_hi);
void pc_profile_stop(void);
void pc_profile_account(uint32_t pc, uint32_t cycles);

/* The guest can talk to the profiler with byte writes to ROM addresses 4-11
 * (ignored by a real QL) while the profiler runs: 4 = record a mark with the
 * written value; 5 = close a section: the busiest addresses are saved with
 * that value and the counters are cleared. Other addresses are ignored. */
void pc_profile_guest_write(uint32_t addr, uint8_t value);

/* Returns a malloc'd, big-endian payload and clears counters, marks and
 * sections:
 *   cycles since the last dump or start (hi, lo), distinct addresses, rows,
 *   marks, sections;
 *   rows:     (address, cycles) sorted by cycles, highest first;
 *   marks:    (kind, value, cycles since start hi, lo);
 *   sections: (value, cycles hi, lo, distinct addresses, rows, rows...). */
uint8_t *pc_profile_dump(uint32_t top, uint32_t *size);
