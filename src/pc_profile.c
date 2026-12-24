/* Per-address cycle profiler. Only the emulation thread touches it. */
#include "pc_profile.h"

#include <stdlib.h>
#include <string.h>

extern uint64_t ql_cycles; /* iexl_general.c */

#define MAX_MARKS 4096
#define MAX_SECTIONS 64

struct mark {
	uint8_t kind, value;
	uint64_t cycles;
};

struct row {
	uint32_t address, cycles;
};

struct section {
	uint8_t value;
	uint64_t elapsed, cycles;
	uint32_t distinct, rows;
	struct row *top; /* all of them, by cycles */
};

uint32_t *pc_profile_counts;
static uint32_t lib_lo, lib_hi, last_pc;
static uint64_t session_start, interval_start;
static struct mark marks[MAX_MARKS];
static struct section sections[MAX_SECTIONS];
static uint32_t nmarks, nsections, lost;
static uint32_t base, next_base; /* of the program, from the guest */
static int32_t rel_lo, rel_hi; /* library, from base */

static void clear_counters(void)
{
	memset(pc_profile_counts, 0, PC_PROFILE_SLOTS * sizeof(uint32_t));
	interval_start = ql_cycles;
}

static void clear_sections(void)
{
	while (nsections)
		free(sections[--nsections].top);
	nmarks = lost = 0;
}

int pc_profile_start(int32_t lo, int32_t hi, int relative)
{
	if (!pc_profile_counts &&
	    !(pc_profile_counts = calloc(PC_PROFILE_SLOTS, sizeof(uint32_t))))
		return 0;
	/* Cycles spent in [lo, hi) are charged to the last address outside it,
	 * that is, to the caller of the library. */
	lib_lo = relative ? 0 : lo;
	lib_hi = relative ? 0 : hi;
	rel_lo = relative ? lo : 0;
	rel_hi = relative ? hi : 0;
	clear_sections();
	base = last_pc = 0;
	session_start = ql_cycles;
	clear_counters();
	return 1;
}

void pc_profile_stop(void)
{
	clear_sections();
	free(pc_profile_counts);
	pc_profile_counts = NULL;
}

void pc_profile_account(uint32_t pc, uint32_t cycles)
{
	if (pc >= 2 * PC_PROFILE_SLOTS)
		return;
	if (pc >= lib_lo && pc < lib_hi)
		pc = last_pc;
	else
		last_pc = pc;
	pc_profile_counts[pc >> 1] += cycles;
}

static int by_cycles(const void *a, const void *b)
{
	uint32_t x = pc_profile_counts[*(const uint32_t *)a];
	uint32_t y = pc_profile_counts[*(const uint32_t *)b];
	return (x < y) - (x > y);
}

/* All the addresses with cycles, the busiest first; NULL = no memory */
static struct row *all_rows(uint32_t *distinct)
{
	uint32_t i, used = 0;
	uint32_t *slots;
	struct row *rows;

	for (i = 0; i < PC_PROFILE_SLOTS; i++)
		used += pc_profile_counts[i] != 0;
	slots = malloc((used ? used : 1) * sizeof(*slots));
	rows = malloc((used ? used : 1) * sizeof(*rows));
	if (!slots || !rows) {
		free(slots);
		free(rows);
		return NULL;
	}
	for (i = 0, used = 0; i < PC_PROFILE_SLOTS; i++)
		if (pc_profile_counts[i])
			slots[used++] = i;
	qsort(slots, used, sizeof(*slots), by_cycles);
	for (i = 0; i < used; i++) {
		rows[i].address = slots[i] * 2;
		rows[i].cycles = pc_profile_counts[slots[i]];
	}
	free(slots);
	*distinct = used;
	return rows;
}

void pc_profile_guest_write(uint32_t addr, uint8_t value)
{
	if (addr >= 8) {
		next_base = (next_base << 8) | value;
		if (addr != 11 || next_base == base)
			return;
		/* a new program: leave out what ran before it */
		base = next_base;
		if (rel_lo < rel_hi) {
			lib_lo = base + rel_lo;
			lib_hi = base + rel_hi;
		}
		clear_counters();
		return;
	}
	if (addr == 4) {
		if (nmarks < MAX_MARKS)
			marks[nmarks++] = (struct mark){ 4, value, ql_cycles - session_start };
		else
			lost++;
	} else if (addr == 5) {
		struct section *s = &sections[nsections];
		if (nsections == MAX_SECTIONS || !(s->top = all_rows(&s->distinct))) {
			lost++;
			return;
		}
		s->value = value;
		s->elapsed = ql_cycles - interval_start;
		s->cycles = ql_cycles - session_start;
		nsections++;
		clear_counters();
	}
}

static uint8_t *put_word(uint8_t *bytes, uint32_t value)
{
	bytes[0] = value >> 24;
	bytes[1] = value >> 16;
	bytes[2] = value >> 8;
	bytes[3] = value;
	return bytes + 4;
}

uint8_t *pc_profile_dump(uint32_t top, uint32_t section_top,
			 enum pc_profile_clear clear, uint32_t *size)
{
	uint32_t distinct = 0, count, i, j;
	struct row *rows = NULL;
	uint64_t elapsed = ql_cycles - interval_start;
	size_t total = 32 + (size_t)nmarks * 16;
	uint8_t *out, *p;

	if (top) {
		if (!(rows = all_rows(&distinct)))
			return NULL;
	} else { /* a client that polls for marks: do not sort */
		for (i = 0; i < PC_PROFILE_SLOTS; i++)
			distinct += pc_profile_counts[i] != 0;
	}
	count = top < distinct ? top : distinct;
	total += (size_t)count * 8;
	for (i = 0; i < nsections; i++) {
		struct section *s = &sections[i];
		s->rows = section_top < s->distinct ? section_top : s->distinct;
		total += 28 + (size_t)s->rows * 8;
	}
	if (!(out = malloc(total))) {
		free(rows);
		return NULL;
	}

	p = put_word(out, elapsed >> 32);
	p = put_word(p, (uint32_t)elapsed);
	p = put_word(p, distinct);
	p = put_word(p, count);
	p = put_word(p, nmarks);
	p = put_word(p, nsections);
	p = put_word(p, base);
	p = put_word(p, lost);
	for (i = 0; i < count; i++) {
		p = put_word(p, rows[i].address);
		p = put_word(p, rows[i].cycles);
	}
	for (i = 0; i < nmarks; i++) {
		p = put_word(p, marks[i].kind);
		p = put_word(p, marks[i].value);
		p = put_word(p, marks[i].cycles >> 32);
		p = put_word(p, (uint32_t)marks[i].cycles);
	}
	for (i = 0; i < nsections; i++) {
		struct section *s = &sections[i];
		p = put_word(p, s->value);
		p = put_word(p, s->elapsed >> 32);
		p = put_word(p, (uint32_t)s->elapsed);
		p = put_word(p, s->cycles >> 32);
		p = put_word(p, (uint32_t)s->cycles);
		p = put_word(p, s->distinct);
		p = put_word(p, s->rows);
		for (j = 0; j < s->rows; j++) {
			p = put_word(p, s->top[j].address);
			p = put_word(p, s->top[j].cycles);
		}
	}
	free(rows);
	if (clear != PC_PROFILE_KEEP)
		clear_sections();
	if (clear == PC_PROFILE_CLEAR)
		clear_counters();
	*size = total;
	return out;
}
