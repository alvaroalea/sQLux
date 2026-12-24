/* Environment variables and signals to drive sQLux from test scripts. */
#include "test_hooks.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include "QL68000.h"
#include "QL_screen.h"
#include "ice.h"
#include "mcp_bridge.h"
#include "pc_profile.h"
#include "qimi.h"
#include "qimsi.h"
#include "thor.h"

extern uint32_t mem_limit;

static volatile sig_atomic_t dump_wanted, keys_wanted;
static const char *mouse_script;

static void on_signal(int sig)
{
	if (sig == SIGUSR1)
		dump_wanted = 1;
	else
		keys_wanted = 1;
}

void test_hooks_open(void)
{
	const char *path = getenv("SQLUX_PROF");
	const char *lib = getenv("SQLUX_PROF_LIB");
	long lo = 0, hi = 0;

	if (getenv("SQLUX_DUMP") || getenv("SQLUX_KEYS")) {
		signal(SIGUSR1, on_signal);
		signal(SIGUSR2, on_signal);
	}
	mouse_script = getenv("SQLUX_MOUSE");
	if (path && *path) {
		if (lib && sscanf(lib, "%ld %ld", &lo, &hi) != 2)
			lo = hi = 0;
		if (!pc_profile_to_file(path, lo, hi))
			fprintf(stderr, "SQLUX_PROF: not enough memory\n");
	}
}

static void dump_screen(void)
{
	const char *path = getenv("SQLUX_DUMP");
	const char *base = getenv("SQLUX_DUMPBASE");
	uint32_t from = base ? strtoul(base, NULL, 0) : qlscreen.qm_lo;
	uint32_t size = qlscreen.qm_len;
	FILE *f;

	if (!path || !*path)
		return;
	if (from >= mem_limit || size > mem_limit - from) {
		fprintf(stderr, "SQLUX_DUMPBASE: address out of range\n");
		return;
	}
	if (!(f = fopen(path, "wb"))) {
		perror(path);
		return;
	}
	fwrite((const uint8_t *)memBase + from, 1, size, f);
	fclose(f);
}

static void play_keys(void)
{
	const char *path = getenv("SQLUX_KEYS");
	char line[64];
	int code;
	FILE *f;

	if (!path || !(f = fopen(path, "r")))
		return;
	while (fgets(line, sizeof(line), f))
		if ((line[0] == 'd' || line[0] == 'u') &&
		    sscanf(line + 1, "%i", &code) == 1 && code >= 0 &&
		    code < 64)
			QLSDLMCPKeyrow(code, line[0] == 'd');
	fclose(f);
	if ((f = fopen(path, "w")))
		fclose(f);
}

int host_mouse_mapped(void)
{
	return qimsi_mapped || qimi_mapped || ice_mapped || thor_mapped;
}

void host_mouse_move(int dx, int dy)
{
	if (qimsi_mapped) qimsi_move(dx, dy);
	if (qimi_mapped) qimi_move(dx, dy);
	if (ice_mapped) ice_move(dx, dy);
	if (thor_mapped) thor_move(dx, dy);
}

void host_mouse_buttons(int buttons)
{
	if (qimsi_mapped) qimsi_buttons(buttons);
	if (qimi_mapped) qimi_buttons(buttons & 3); /* it has two */
	if (ice_mapped) ice_buttons(buttons);
	if (thor_mapped) thor_buttons(buttons);
}

static void play_mouse(void)
{
	while (mouse_script && *mouse_script) {
		unsigned at;
		int dx, dy, buttons, used = 0;

		if (sscanf(mouse_script, "%u:%d,%d,%d%n", &at, &dx, &dy,
			   &buttons, &used) != 4) {
			fprintf(stderr, "SQLUX_MOUSE: can not read \"%s\"\n",
				mouse_script);
			mouse_script = NULL;
			return;
		}
		if (SDL_GetTicks() < at)
			return;
		mouse_script += used;
		if (*mouse_script == ';')
			mouse_script++;
		host_mouse_move(dx, dy);
		host_mouse_buttons(buttons);
	}
}

void test_hooks_poll(void)
{
	if (dump_wanted) {
		dump_wanted = 0;
		dump_screen();
	}
	if (keys_wanted) {
		keys_wanted = 0;
		play_keys();
	}
	play_mouse();
}
