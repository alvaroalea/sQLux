#pragma once

#include <stdint.h>

/* Per-address cycle profiler, driven by the MCP bridge. */

#define PC_PROFILE_SLOTS 0x80000 /* one slot per even address below 1 MiB */

extern uint32_t *pc_profile_counts; /* NULL while the profiler is off */

/* The cycles in lib_lo-lib_hi are charged to the caller. If relative, they are
 * offsets from the address that the guest gives for its program, and have no
 * effect until then. */
int pc_profile_start(int32_t lib_lo, int32_t lib_hi, int relative);
void pc_profile_stop(void);
void pc_profile_account(uint32_t pc, uint32_t cycles);

/* The guest can talk to the profiler with byte writes to ROM addresses 4-11
 * (ignored by a real QL) while the profiler runs: 4 = record a mark with the
 * written value; 5 = close a section: the counters are saved with
 * that value and the counters are cleared; 8-11 = the address where the
 * program is loaded, high byte first, to match the addresses with its map;
 * the counters are cleared if it is a new one. */
void pc_profile_guest_write(uint32_t addr, uint8_t value);

/* Returns a malloc'd, big-endian payload, with up to top rows and section_top
 * rows for each section:
 *   cycles since the last dump or start (hi, lo), distinct addresses, rows,
 *   marks, sections, base given by the guest (0 = none), marks and sections
 *   lost because there were too many;
 *   rows:     (address, cycles) sorted by cycles, highest first;
 *   marks:    (kind, value, cycles since start hi, lo);
 *   sections: (value, cycles hi, lo, end in cycles since start hi, lo,
 *             distinct addresses, rows, rows...).
 * Then the counters, marks and sections restart (CLEAR), stay (KEEP), or only
 * the marks and sections are removed (TAKE). */
enum pc_profile_clear { PC_PROFILE_CLEAR, PC_PROFILE_KEEP, PC_PROFILE_TAKE };
uint8_t *pc_profile_dump(uint32_t top, uint32_t section_top,
			 enum pc_profile_clear clear, uint32_t *size);
