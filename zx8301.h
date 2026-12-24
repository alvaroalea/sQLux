/*
 * zx8301.h - ZX8301 beam position and memory contention in clock cycles
 *
 * The frame interrupt always follows the real video signal: 50 Hz for PAL and
 * 60 Hz for NTSC, paced by the host clock. What happens within a frame (beam
 * position, RAM contention, line by line screen capture) is placed by
 * counting emulated clock cycles from the vertical sync.
 */

#ifndef ZX8301_H
#define ZX8301_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZX_CPU_HZ            7500000
#define ZX_VISIBLE_LINES     256
#define ZX_RAM_BASE          0x20000
#define ZX_RAM_SIZE          0x20000

/* Bytes of the internal RAM, from ZX_RAM_BASE, on the 8 bit bus of the QL:
 * all of them (128K) with the 68008, the first 64K with a 68000 or 68020 (the
 * rest of the RAM and the ROM are on the wide bus of the CPU) */
#define ZX_SLOW_RAM_FAST_CPU 0x10000

/* Timing hooks active in the current frame (check before calling them) */
extern int zx_contention;
/* Size of the RAM region that the hooks take care of (see above) */
extern uint32_t zx_ram_span;

/*
 * CPU model: 68008 (the original QL, default), 68000 (16 bit bus, 16 MHz) or
 * 68020 (32 bit bus, 25 MHz). Call before zx8301_init().
 *  - 68008: contention of the ZX8301 on every access to the 128K of RAM.
 *  - 68000/68020: only writes to the first 64K of RAM wait for the ZX8301
 *    (if contention is enabled). Those 64K, and the I/O area, are on the 8 bit
 *    bus of the QL, so their accesses cost one 4 cycle access per byte; the
 *    rest of the RAM and the ROM have no contention and use the wide bus.
 * The clock is a multiple of the SPEED option, see zx8301_cpu_mult().
 */
void     zx8301_set_cpu(int cpu);
/* Clock of the CPU in units of the 7.5 MHz of a QL (1, 2 or 8), by which
 * SPEED is multiplied: SPEED = 2 with a 68020 is a 50 MHz CPU */
unsigned zx8301_cpu_mult(void);

/* ntsc: 0 = PAL (50 Hz, 312 lines), 1 = NTSC (60 Hz, 262 lines)
 * vsync_lines: lines from the frame interrupt to the first visible line
 *              (< 0 = default: 36 for PAL, 4 for NTSC) */
void     zx8301_init(int contention, int ntsc, int vsync_lines);

unsigned zx8301_hz(void);                  /* 50 or 60 */
unsigned zx8301_lines(void);               /* lines per frame */
unsigned zx8301_first_visible(void);
/* Pixel of each line at which the ZX8301 fetches the first word */
extern const int zx8301_fetch_px;
/* Cycles of a number of pixel clocks, for a frame of frame_len cycles */
uint64_t zx8301_px_cycles(uint64_t frame_len, uint64_t px);       /* lines from VSYNC to line 0 */
/* Cycles per speed unit: speed = SPEED * 20 units per frame, so SPEED = 1
 * gives ZX_CPU_HZ / hz cycles per frame (7.5 MHz). */
unsigned zx8301_speed_unit(void);
/* Frame length: native (whole lines at 7.5 MHz) and at a given speed */
unsigned zx8301_frame_cycles(void);
uint64_t zx8301_frame_budget(int speed);

/* Cycle at which visible line vline (0..255) starts, in a frame that began
 * with the vertical sync at frame_start and lasts frame_len cycles (0 means
 * unlimited speed). Lines last 64 us (PAL) or 63.2 us (NTSC) of that clock. */
uint64_t zx8301_line_time(uint64_t frame_start, uint64_t frame_len,
			  unsigned vline);

/* Vertical sync: a frame starts at cycle 'now'. speed as in unixstuff.c */
void     zx8301_frame(uint64_t now, int speed);

/* Start of an instruction: bus time and program fetch from RAM */
void     zx8301_insn(uint64_t t0, uint32_t pc_addr, unsigned prog_words);
/* Data access of 'bytes' bytes to the internal RAM */
void     zx8301_ram(unsigned bytes, int is_write);
/* Access of 'bytes' bytes to the peripheral registers */
void     zx8301_io(unsigned bytes, int is_write);

static inline int zx8301_is_ram(uint32_t addr)
{
	return (uint32_t)(addr - ZX_RAM_BASE) < zx_ram_span;
}

#ifdef __cplusplus
}
#endif

#endif /* ZX8301_H */
