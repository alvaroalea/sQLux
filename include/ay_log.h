#pragma once

#include <stdint.h>

/* Log of the writes to the AY registers (QSound and QLIONT), driven by the MCP
 * bridge. Only the emulation thread touches it. */

extern struct ay_write *ay_log_writes; /* NULL while the log is off */

int ay_log_start(void);
void ay_log_stop(void);
void ay_log_add(uint8_t reg, uint8_t value);

/* Returns a malloc'd, big-endian payload and empties the log: writes, writes
 * lost because the log was full, (register << 8 | value, cycles since start
 * hi, lo)... */
uint8_t *ay_log_read(uint32_t *size);
