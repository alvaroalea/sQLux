/* Log of the writes to the AY registers. */
#include "ay_log.h"

#include <stdlib.h>

extern uint64_t ql_cycles; /* iexl_general.c */

#define MAX_WRITES 65536

struct ay_write {
	uint64_t cycles;
	uint8_t reg, value;
};

struct ay_write *ay_log_writes;
static uint32_t nwrites, lost;
static uint64_t start;

int ay_log_start(void)
{
	if (!ay_log_writes &&
	    !(ay_log_writes = malloc(MAX_WRITES * sizeof(*ay_log_writes))))
		return 0;
	nwrites = lost = 0;
	start = ql_cycles;
	return 1;
}

void ay_log_stop(void)
{
	free(ay_log_writes);
	ay_log_writes = NULL;
}

void ay_log_add(uint8_t reg, uint8_t value)
{
	if (nwrites < MAX_WRITES)
		ay_log_writes[nwrites++] =
			(struct ay_write){ ql_cycles - start, reg, value };
	else
		lost++;
}

static uint8_t *put_word(uint8_t *bytes, uint32_t value)
{
	bytes[0] = value >> 24;
	bytes[1] = value >> 16;
	bytes[2] = value >> 8;
	bytes[3] = value;
	return bytes + 4;
}

uint8_t *ay_log_read(uint32_t *size)
{
	uint8_t *out, *p;

	*size = 8 + nwrites * 12;
	if (!(out = malloc(*size)))
		return NULL;
	p = put_word(out, nwrites);
	p = put_word(p, lost);
	for (uint32_t i = 0; i < nwrites; i++) {
		const struct ay_write *w = &ay_log_writes[i];
		p = put_word(p, (uint32_t)w->reg << 8 | w->value);
		p = put_word(p, w->cycles >> 32);
		p = put_word(p, (uint32_t)w->cycles);
	}
	nwrites = lost = 0;
	return out;
}
