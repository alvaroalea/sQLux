/* Per-address cycle profiler. Only the emulation thread touches it. */
#include "pc_profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t ql_cycles; /* iexl_general.c */

#define MAX_MARKS 4096
#define MAX_SECTIONS 64
#define SECTION_ROWS 32

struct mark {
	uint8_t kind, value;
	uint64_t cycles;
};

struct row {
	uint32_t address, cycles;
};

struct section {
	uint8_t value;
	uint64_t elapsed;
	uint32_t distinct, rows;
	struct row top[SECTION_ROWS];
};

uint32_t *pc_profile_counts;
static uint32_t lib_lo, lib_hi, last_pc;
static uint64_t session_start, interval_start;
static struct mark marks[MAX_MARKS];
static struct section sections[MAX_SECTIONS];
static uint32_t nmarks, nsections;
static uint32_t base; /* of the program, from the guest */
static const char *file_path; /* SQLUX_PROF */
static long file_lib_lo, file_lib_hi;
static int file_started;

static void clear_counters(void)
{
	memset(pc_profile_counts, 0, PC_PROFILE_SLOTS * sizeof(uint32_t));
	interval_start = ql_cycles;
}

int pc_profile_start(uint32_t lo, uint32_t hi)
{
	if (!pc_profile_counts &&
	    !(pc_profile_counts = calloc(PC_PROFILE_SLOTS, sizeof(uint32_t))))
		return 0;
	/* Cycles spent in [lo, hi) are charged to the last address outside it,
	 * that is, to the caller of the library. */
	lib_lo = lo;
	lib_hi = hi;
	nmarks = nsections = 0;
	base = last_pc = 0;
	session_start = ql_cycles;
	clear_counters();
	return 1;
}

int pc_profile_to_file(const char *path, long lo, long hi)
{
	if (!pc_profile_start(0, 0))
		return 0;
	file_path = path;
	file_lib_lo = lo;
	file_lib_hi = hi;
	return 1;
}

static void write_file(uint32_t addr, uint8_t value)
{
	FILE *f = fopen(file_path, "a");
	uint32_t i;

	if (!f)
		return;
	if (addr == 4) {
		fprintf(f, "MARK %d %llu\n", value,
			(unsigned long long)ql_cycles);
	} else {
		fprintf(f, "DUMP %d %u %llu\n", value, base,
			(unsigned long long)(ql_cycles - interval_start));
		for (i = 0; i < PC_PROFILE_SLOTS; i++)
			if (pc_profile_counts[i])
				fprintf(f, "%u %u\n", i * 2,
					pc_profile_counts[i]);
		fprintf(f, "END\n");
	}
	fclose(f);
}

void pc_profile_stop(void)
{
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

/* The busiest addresses, in the caller's array of at least `top` rows. */
static int top_rows(uint32_t top, struct row *rows, uint32_t *distinct,
		    uint32_t *count)
{
	uint32_t i, used = 0;
	uint32_t *slots;

	for (i = 0; i < PC_PROFILE_SLOTS; i++)
		used += pc_profile_counts[i] != 0;
	if (!(slots = malloc((used ? used : 1) * sizeof(*slots))))
		return 0;
	for (i = 0, used = 0; i < PC_PROFILE_SLOTS; i++)
		if (pc_profile_counts[i])
			slots[used++] = i;
	qsort(slots, used, sizeof(*slots), by_cycles);
	*distinct = used;
	*count = top < used ? top : used;
	for (i = 0; i < *count; i++) {
		rows[i].address = slots[i] * 2;
		rows[i].cycles = pc_profile_counts[slots[i]];
	}
	free(slots);
	return 1;
}

void pc_profile_guest_write(uint32_t addr, uint8_t value)
{
	if (file_path && !file_started) {
		file_started = 1;
		clear_counters();
	}
	if (addr >= 8) {
		base = (base << 8) | value;
		if (addr == 11 && file_lib_hi) {
			lib_lo = base + file_lib_lo;
			lib_hi = base + file_lib_hi;
		}
		return;
	}
	if (file_path && (addr == 4 || addr == 5)) {
		write_file(addr, value);
		if (addr == 5)
			clear_counters();
		return;
	}
	if (addr == 4 && nmarks < MAX_MARKS) {
		marks[nmarks++] = (struct mark){ 4, value, ql_cycles - session_start };
	} else if (addr == 5 && nsections < MAX_SECTIONS) {
		struct section *s = &sections[nsections];
		if (!top_rows(SECTION_ROWS, s->top, &s->distinct, &s->rows))
			return;
		s->value = value;
		s->elapsed = ql_cycles - interval_start;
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

uint8_t *pc_profile_dump(uint32_t top, uint32_t *size)
{
	struct row *rows = malloc((top ? top : 1) * sizeof(*rows));
	uint32_t distinct, count, i, j;
	uint64_t elapsed = ql_cycles - interval_start;
	size_t total = 28 + (size_t)nmarks * 16;
	uint8_t *out, *p;

	if (!rows || !top_rows(top, rows, &distinct, &count)) {
		free(rows);
		return NULL;
	}
	total += (size_t)count * 8;
	for (i = 0; i < nsections; i++)
		total += 20 + (size_t)sections[i].rows * 8;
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
		p = put_word(p, s->distinct);
		p = put_word(p, s->rows);
		for (j = 0; j < s->rows; j++) {
			p = put_word(p, s->top[j].address);
			p = put_word(p, s->top[j].cycles);
		}
	}
	free(rows);
	nmarks = nsections = 0;
	clear_counters();
	*size = total;
	return out;
}
