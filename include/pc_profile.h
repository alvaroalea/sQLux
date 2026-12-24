#pragma once

#include <stdint.h>

/* Per-address cycle profiler, driven by the MCP bridge or, with SQLUX_PROF,
 * by the guest. */

#define PC_PROFILE_SLOTS 0x80000 /* one slot per even address below 1 MiB */

extern uint32_t *pc_profile_counts; /* NULL while the profiler is off */

int pc_profile_start(uint32_t lib_lo, uint32_t lib_hi);
/* From the start, with the marks and the sections written to a file as they
 * happen (appended): "MARK value cycles" with the total cycles, and "DUMP value
 * base cycles", a line "address cycles" for each address, and "END". The
 * counters start with the first write of the guest. The library is at lo-hi
 * from the base that the guest gives. 0 = no memory */
int pc_profile_to_file(const char *path, long lib_lo, long lib_hi);
void pc_profile_stop(void);
void pc_profile_account(uint32_t pc, uint32_t cycles);

/* The guest can talk to the profiler with byte writes to ROM addresses 4-11
 * (ignored by a real QL) while the profiler runs: 4 = record a mark with the
 * written value; 5 = close a section: the busiest addresses are saved with
 * that value and the counters are cleared; 8-11 = the address where the
 * program is loaded, high byte first, to match the addresses with its map. */
void pc_profile_guest_write(uint32_t addr, uint8_t value);

/* Returns a malloc'd, big-endian payload and clears counters, marks and
 * sections:
 *   cycles since the last dump or start (hi, lo), distinct addresses, rows,
 *   marks, sections, base given by the guest (0 = none);
 *   rows:     (address, cycles) sorted by cycles, highest first;
 *   marks:    (kind, value, cycles since start hi, lo);
 *   sections: (value, cycles hi, lo, distinct addresses, rows, rows...). */
uint8_t *pc_profile_dump(uint32_t top, uint32_t *size);
