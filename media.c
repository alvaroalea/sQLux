/*
 * SPDX-License-Identifier: Zlib
 *
 * Change of the media while the QL is running: a menu over the picture of the
 * QL with the drives, and the dialogs of the system to choose the file.
 *
 * The menu belongs to the host thread. The change is asked with a request,
 * served by QLRunStep() between two instructions of the 68008, like the
 * reset; the QL goes on running meanwhile. The drives are only changed by the
 * emulator thread, with the lock taken; the menu takes it to read them.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "emudisk.h"
#include "mdv.h"
#include "media.h"
#include "qubide.h"
#include "trump.h"

#define MAX_UNITS (MAXDEV * 8 + MDV_MAX_DRIVES + TRUMP_DRIVES + QUBIDE_DISKS)
#define ROWS 12 /* drives seen at once */
#define COLS 60 /* width of the text in the menu, in characters */

struct unit {
	int fs, drive;
	char name[24];
	char *path; /* of the last medium */
	bool empty;
	const char *note; /* after the path, or NULL */
};

#define LED_MS 120 /* that a LED stays on, as the disks do */

static SDL_Window *main_window;
static SDL_AtomicInt used[FS_KINDS][QUBIDE_DISKS]; /* time of the last use */
static SDL_Mutex *lock;

/* the request; path and message are protected by the lock */
static SDL_AtomicInt request;
static enum { CHANGE, CREATE, ADD, REMOVE } req_what;
static int req_fs, req_drive;
static char *req_path; /* ADD: the name, without the number */
static int new_fs = -1, new_drive; /* unit to select, if not -1 */
static bool added[MAXDEV][8]; /* not from the .ini: they can be removed */
static char message[COLS + 1];
static bool message_bad;

/* only the host thread */
static bool is_open;
static int selected, first; /* drive, and the one in the first row */
static bool naming; /* writing the name of a new unit */
static char new_name[MEDIA_NAME_LEN + 2];

/* of the drive whose dialog is open */
static SDL_AtomicInt dialog_open;
static int dialog_fs, dialog_drive;
static int dialog_what; /* CHANGE or CREATE */

void mediaInit(SDL_Window *window)
{
	main_window = window;
	lock = SDL_CreateMutex();
}

void mediaUsed(int fs, int drive)
{
	SDL_SetAtomicInt(&used[fs][drive], (int)((Uint32)SDL_GetTicks() | 1));
}

/* only the end of a long text is useful, if it is a path */
static void fit(char *dest, size_t size, const char *text, size_t width)
{
	size_t n = strlen(text);

	if (width >= size)
		width = size - 1;
	if (n <= width) {
		SDL_strlcpy(dest, text, size);
		return;
	}
	text += n - (width - 3);
	while ((*text & 0xC0) == 0x80) /* not in the middle of a character */
		text++;
	SDL_snprintf(dest, size, "...%s", text);
}

/* ------------------------------------------------------------------ */
/* start-up                                                           */

static struct {
	const char *name, *who;
} reserved[4];

void mediaReserve(const char *name, const char *who)
{
	int i;

	for (i = 0; i < 4; i++)
		if (!reserved[i].name) {
			reserved[i].name = name;
			reserved[i].who = who;
			return;
		}
}

const char *mediaReservedBy(const char *name)
{
	int i;

	for (i = 0; i < 4 && reserved[i].name; i++)
		if (!SDL_strcasecmp(reserved[i].name, name))
			return reserved[i].who;
	return NULL;
}

/* ------------------------------------------------------------------ */
/* new media                                                          */

/* As they are bought, before the first FORMAT. Only for the interfaces that
 * are emulated: the QL can not format the files of a DEVICE. To add another one
 * (the cartridges of FS_TAPE), add its line to blanks[] */
static bool blank_floppy(FILE *fp)
{
	static const char sector[512];
	int i;

	for (i = 0; i < 80 * 2 * 9; i++)
		if (fwrite(sector, 1, sizeof(sector), fp) != sizeof(sector))
			return false;
	return true;
}

static const struct blank {
	int fs;
	const char *key; /* for the last line of the menu */
	const char *ext; /* if the name has none */
	bool (*write)(FILE *fp);
} blanks[] = {
	{ FS_TRUMP, "N new 720K disk", ".img", blank_floppy },
};

static const struct blank *blank_for(int fs)
{
	size_t i;

	for (i = 0; i < sizeof(blanks) / sizeof(blanks[0]); i++)
		if (blanks[i].fs == fs)
			return &blanks[i];
	return NULL;
}

/* ------------------------------------------------------------------ */
/* the emulator thread                                                */

static void unit_name(char *s, size_t size, int fs, int drive)
{
	SDL_snprintf(s, size, "%s%d",
		     fs == FS_TAPE   ? "MDV" :
		     fs == FS_TRUMP  ? "FLP" :
		     fs == FS_QUBIDE ? "IDE" :
				       qdevs[fs].qname,
		     drive + 1);
}

/* The image that is in a drive, or NULL if it is empty or has a folder */
static const char *image_in(int fs, int drive)
{
	bool present;
	int state;
	const char *path;

	if (fs == FS_TAPE) {
		path = mdv_path(drive, &present);
		return present ? path : NULL;
	}
	if (fs == FS_TRUMP) {
		path = trump_path(drive + 1, &state);
		return state == TRUMP_DISK || state == TRUMP_WAITS ? path : NULL;
	}
	if (fs == FS_QUBIDE) {
		path = qubide_path(drive + 1, &state);
		return state == QUBIDE_DISK || state == QUBIDE_WAITS ? path :
								       NULL;
	}
	return qdevs[fs].qname && qdevs[fs].Present[drive] &&
			       qdevs[fs].Where[drive] == 1 ?
		       qdevs[fs].mountPoints[drive] :
		       NULL;
}

static int drives_of(int fs)
{
	return fs == FS_TAPE   ? MDV_MAX_DRIVES :
	       fs == FS_TRUMP  ? TRUMP_DRIVES :
	       fs == FS_QUBIDE ? QUBIDE_DISKS :
				 8;
}

static const char *change(int fs, int drive, const char *path)
{
	int i, k;

	if (path) {
		const char *now = image_in(fs, drive);

		if (now && mediaSameFile(now, path))
			return NULL;
		for (i = 0; i <= FS_QUBIDE; i++)
			for (k = 0; k < drives_of(i); k++) {
				now = image_in(i, k);
				if ((i != fs || k != drive) && now &&
				    mediaSameFile(now, path))
					return "it is already in another drive";
			}
	}
	if (fs == FS_TAPE)
		return mdv_change(drive, path);
	if (fs == FS_TRUMP)
		return trump_change(drive + 1, path);
	if (fs == FS_QUBIDE)
		return qubide_change(drive + 1, path);
	return MdvChangeMedium(fs, drive, path);
}

/* Makes the file of the request and puts it in the drive. A file that exists
 * is never overwritten, but some dialogs leave an empty one */
static const char *create(void)
{
	const struct blank *b = blank_for(req_fs);
	const char *name = req_path, *c, *bad;
	struct stat st;
	FILE *fp;
	bool ok;

	for (c = req_path; *c; c++)
		if (*c == '/' || *c == '\\')
			name = c + 1;
	if (!strchr(name, '.')) {
		char *path = NULL;

		if (SDL_asprintf(&path, "%s%s", req_path, b->ext) < 0)
			return "not enough memory";
		free(req_path);
		req_path = strdup(path);
		SDL_free(path);
	}
	if (stat(req_path, &st) == 0 &&
	    (!S_ISREG(st.st_mode) || st.st_size != 0))
		return "the file already exists, give another name";
	fp = fopen(req_path, "wb");
	if (!fp)
		return "the file can not be created";
	ok = b->write(fp);
	if (fclose(fp) || !ok)
		bad = "the file can not be written";
	else
		bad = change(req_fs, req_drive, req_path);
	if (bad)
		remove(req_path);
	return bad;
}

static void serve_change(void)
{
	const char *bad = req_what == CREATE ?
				  create() :
				  change(req_fs, req_drive, req_path);
	char what[COLS + 1], name[24];

	message_bad = bad != NULL;
	unit_name(name, sizeof(name), req_fs, req_drive);
	if (bad) {
		SDL_strlcpy(message, bad, sizeof(message));
		fprintf(stderr, "SQLUX WARNING: %s not changed, %s: %s\n",
			name, req_path ? req_path : "", bad);
		return;
	}
	fit(what, sizeof(what), req_path ? req_path : "(empty)", COLS - 12);
	SDL_snprintf(message, sizeof(message), "%s = %s", name, what);
	printf("%s = %s\n", name, req_path ? req_path : "(empty)");
	fflush(stdout);
}

static void serve_add(void)
{
	const char *bad = mediaReservedBy(req_path);
	int fs = 0;

	if (bad) {
		SDL_snprintf(message, sizeof(message), "%s all the %s drives",
			     bad, req_path);
		message_bad = true;
		return;
	}
	bad = MdvAddUnit(req_path, req_drive, &fs);
	message_bad = bad != NULL;
	if (bad) {
		SDL_snprintf(message, sizeof(message), "%s%d: %s", req_path,
			     req_drive + 1, bad);
		return;
	}
	added[fs][req_drive] = true;
	SDL_snprintf(message, sizeof(message), "%s%d added", req_path,
		     req_drive + 1);
	printf("%s\n", message);
	fflush(stdout);
	new_fs = fs;
	new_drive = req_drive;
}

static void serve_remove(void)
{
	const char *bad = MdvRemoveUnit(req_fs, req_drive);

	message_bad = bad != NULL;
	if (!bad)
		added[req_fs][req_drive] = false;
	SDL_snprintf(message, sizeof(message), "%s%d %s", qdevs[req_fs].qname,
		     req_drive + 1, bad ? bad : "removed");
}

void mediaServe(void)
{
	if (!SDL_GetAtomicInt(&request))
		return;
	SDL_LockMutex(lock);
	switch (req_what) {
	case CHANGE:
	case CREATE:
		serve_change();
		break;
	case ADD:
		serve_add();
		break;
	case REMOVE:
		serve_remove();
		break;
	}
	free(req_path);
	req_path = NULL;
	SDL_SetAtomicInt(&request, 0);
	SDL_UnlockMutex(lock);
}

/* ------------------------------------------------------------------ */
/* the host thread                                                    */

static void say(const char *text, bool bad)
{
	SDL_LockMutex(lock);
	SDL_strlcpy(message, text, sizeof(message));
	message_bad = bad;
	SDL_UnlockMutex(lock);
}

static void ask(int what, int fs, int drive, const char *path)
{
	SDL_LockMutex(lock);
	if (SDL_GetAtomicInt(&request)) {
		SDL_strlcpy(message, "the last change is not done yet",
			    sizeof(message));
		message_bad = true;
	} else {
		message[0] = 0;
		req_what = what;
		req_fs = fs;
		req_drive = drive;
		req_path = path ? strdup(path) : NULL;
		SDL_SetAtomicInt(&request, 1);
	}
	SDL_UnlockMutex(lock);
}

static void add_unit(struct unit *u, int fs, int drive, const char *path)
{
	u->fs = fs;
	u->drive = drive;
	unit_name(u->name, sizeof(u->name), fs, drive);
	u->path = path ? strdup(path) : NULL;
	u->note = NULL;
}

/* The RAM disks are not media: their directories are made for this run, and
 * with "clean" they are deleted at the end with all that is in them */
static int get_units(struct unit *units)
{
	int fs, k, n = 0;

	SDL_LockMutex(lock);
	/* the interfaces that are emulated have always all their drives */
	if (mediaReservedBy("MDV"))
		for (k = 0; k < MDV_MAX_DRIVES; k++) {
			bool present;

			add_unit(&units[n++], FS_TAPE, k, mdv_path(k, &present));
			units[n - 1].empty = !present;
		}
	if (trump_mapped)
		for (k = 0; k < TRUMP_DRIVES; k++) {
			int state;

			add_unit(&units[n++], FS_TRUMP, k,
				 trump_path(k + 1, &state));
			units[n - 1].empty = state == TRUMP_EMPTY ||
					     state == TRUMP_NOT_FITTED;
			if (state == TRUMP_NOT_FITTED)
				units[n - 1].note = "(needs a reset)";
			if (state == TRUMP_WAITS)
				units[n - 1].note = "(after ALT F12)";
		}
	if (qubide_fitted())
		for (k = 0; k < QUBIDE_DISKS; k++) {
			int state;

			add_unit(&units[n++], FS_QUBIDE, k,
				 qubide_path(k + 1, &state));
			units[n - 1].empty = state == QUBIDE_EMPTY ||
					     state == QUBIDE_NOT_FITTED;
			if (state == QUBIDE_NOT_FITTED)
				units[n - 1].note = "(needs a reset)";
			if (state == QUBIDE_WAITS)
				units[n - 1].note = "(after ALT F12)";
		}
	for (fs = 0; fs < MAXDEV; fs++) {
		if (!qdevs[fs].qname || !SDL_strcasecmp(qdevs[fs].qname, "RAM"))
			continue;
		for (k = 0; k < 8; k++) {
			if (!qdevs[fs].defined[k])
				continue;
			add_unit(&units[n++], fs, k, qdevs[fs].mountPoints[k]);
			units[n - 1].empty = !qdevs[fs].Present[k];
		}
	}
	SDL_UnlockMutex(lock);
	return n;
}

static void free_units(struct unit *units, int n)
{
	while (n > 0)
		free(units[--n].path);
}

/* may be called from any thread */
static void SDLCALL dialog_done(void *data, const char *const *files,
				int filter)
{
	(void)data;
	(void)filter;
	if (!files)
		say(SDL_GetError(), true);
	else if (*files)
		ask(dialog_what, dialog_fs, dialog_drive, *files);
	SDL_SetAtomicInt(&dialog_open, 0);
}

enum { A_FILE, A_FOLDER, A_NEW_FILE };

static void choose(const struct unit *u, int kind)
{
	char *start = NULL, *end;

	if (SDL_GetAtomicInt(&dialog_open))
		return;
	if (kind == A_FOLDER && u->fs >= MAXDEV) {
		say("this drive can not have a folder", true);
		return;
	}
	if (kind == A_NEW_FILE && !blank_for(u->fs)) {
		say("this drive can not have a new disk made here", true);
		return;
	}

	/* the dialog starts where the last medium was, with a full path */
	if (u->path) {
		bool full = u->path[0] == '/' || u->path[0] == '\\' ||
			    (u->path[0] && u->path[1] == ':');
		char *cwd = full ? NULL : SDL_GetCurrentDirectory();

		SDL_asprintf(&start, "%s%s", cwd ? cwd : "", u->path);
		SDL_free(cwd);
		if (start) {
			end = start + strlen(start);
			while (end > start && end[-1] != '/' && end[-1] != '\\')
				end--;
			if (end > start)
				*end = 0;
		}
	}
	dialog_fs = u->fs;
	dialog_drive = u->drive;
	dialog_what = kind == A_NEW_FILE ? CREATE : CHANGE;
	SDL_SetAtomicInt(&dialog_open, 1);
	say("", false);
	if (kind == A_FOLDER)
		SDL_ShowOpenFolderDialog(dialog_done, NULL, main_window, start,
					 false);
	else if (kind == A_NEW_FILE)
		SDL_ShowSaveFileDialog(dialog_done, NULL, main_window, NULL, 0,
				       start);
	else
		SDL_ShowOpenFileDialog(dialog_done, NULL, main_window, NULL, 0,
				       start, false);
	SDL_free(start);
}

bool mediaMenuIsOpen(void)
{
	return is_open;
}

void mediaMenuToggle(void)
{
	is_open = !is_open;
	naming = false;
	say("", false);
}

/* After the last drive there is a line to add another one. The selection goes
 * to the drive that has just been added */
static void check_selected(const struct unit *units, int n)
{
	int i;

	SDL_LockMutex(lock);
	for (i = 0; i < n && new_fs >= 0; i++)
		if (units[i].fs == new_fs && units[i].drive == new_drive)
			selected = i;
	new_fs = -1;
	SDL_UnlockMutex(lock);
	if (selected > n)
		selected = n;
}

static void name_key(SDL_Keycode sym)
{
	size_t n = strlen(new_name);
	int drive = -1;

	if (sym >= SDLK_KP_1 && sym <= SDLK_KP_9)
		sym = SDLK_1 + (sym - SDLK_KP_1);
	if (((sym >= SDLK_A && sym <= SDLK_Z) ||
	     (sym >= SDLK_0 && sym <= SDLK_9)) &&
	    n < sizeof(new_name) - 1) {
		new_name[n] = SDL_toupper(sym);
		new_name[n + 1] = 0;
	} else if (sym == SDLK_BACKSPACE && n) {
		new_name[n - 1] = 0;
	} else if (sym == SDLK_ESCAPE) {
		naming = false;
		say("", false);
	} else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
		if (n >= 3 && new_name[n - 1] >= '1' && new_name[n - 1] <= '8' &&
		    strcspn(new_name, "0123456789") == n - 1)
			drive = new_name[n - 1] - '1';
		if (drive < 0) {
			say("a name of 2 to 8 letters and a number, 1 to 8",
			    true);
			return;
		}
		new_name[n - 1] = 0;
		naming = false;
		ask(ADD, 0, drive, new_name);
	}
}

void mediaMenuKey(SDL_Keycode sym)
{
	static struct unit units[MAX_UNITS];
	int all, n;

	if (naming) {
		name_key(sym);
		return;
	}
	all = get_units(units);
	check_selected(units, all);
	n = selected < all ? all : 0; /* 0: no drive is selected */
	switch (sym) {
	case SDLK_ESCAPE:
		is_open = false;
		break;
	case SDLK_UP:
		if (selected > 0)
			selected--;
		break;
	case SDLK_DOWN:
		if (selected < all)
			selected++;
		break;
	case SDLK_PAGEUP:
		selected = SDL_max(selected - ROWS, 0);
		break;
	case SDLK_PAGEDOWN:
		selected = SDL_min(selected + ROWS, all);
		break;
	case SDLK_HOME:
		selected = 0;
		break;
	case SDLK_END:
		selected = all;
		break;
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		if (n) {
			choose(&units[selected], A_FILE);
		} else {
			naming = true;
			new_name[0] = 0;
			say("", false);
		}
		break;
	case SDLK_C:
	case SDLK_F:
		if (n)
			choose(&units[selected], A_FOLDER);
		break;
	case SDLK_N:
		if (n)
			choose(&units[selected], A_NEW_FILE);
		break;
	case SDLK_DELETE:
	case SDLK_BACKSPACE:
		if (n && !SDL_GetAtomicInt(&dialog_open))
			ask(units[selected].empty &&
					    units[selected].fs < MAXDEV &&
					    added[units[selected].fs]
						 [units[selected].drive] ?
				    REMOVE :
				    CHANGE,
			    units[selected].fs, units[selected].drive, NULL);
		break;
	default:
		break;
	}
	free_units(units, all);
}

/* The signal that drives the LED is the motor in the microdrives, the select
 * line in the floppies, and the work of the disk itself in the others */
static bool led_on(const struct unit *u)
{
	int t;

	if (u->fs == FS_TAPE)
		return mdv_led(u->drive);
	if (u->fs == FS_TRUMP)
		return trump_led(u->drive + 1);
	t = SDL_GetAtomicInt(&used[u->fs][u->drive]);
	return t && (Uint32)SDL_GetTicks() - (Uint32)t < LED_MS;
}

/* A column at the bottom right, or more if there are many. The size is that of
 * 8 x 4 pixels of MODE 8. The names are shown if there is room for them */
void mediaLedsDraw(SDL_Renderer *r, const SDL_FRect *picture)
{
	static struct unit units[MAX_UNITS];
	int w, h, n, i, all, chars = 0;
	int bar, lw, lh, letter, step, rows, cols, width, x, y;
	bool names;

	SDL_GetRenderOutputSize(r, &w, &h);
	bar = w - (int)SDL_ceilf(picture->x + picture->w);
	lw = (int)(picture->w / 32);
	lh = SDL_max((int)(picture->h / 64), 2);
	if (bar < lw / 2 + 4)
		return;
	lw = SDL_min(lw, bar - 4);

	/* a drive that is not connected has no LED */
	all = get_units(units);
	for (i = n = 0; i < all; i++) {
		if (units[i].note) {
			free(units[i].path);
			continue;
		}
		units[n++] = units[i];
		chars = SDL_max(chars, (int)strlen(units[i].name));
	}
	if (!n)
		return;

	letter = SDL_max(lh / 8, 1); /* pixels of each dot */
	for (;; letter--) {
		names = letter > 0;
		step = SDL_max(lh, letter * 8) + SDL_max(lh / 2, 2);
		rows = SDL_max((h - step) / step, 1);
		cols = (n + rows - 1) / rows;
		width = lw + lh + (names ? chars * 8 * letter + lh : 0);
		if (!names || cols * width + lh <= bar)
			break;
	}
	while (cols > 1 && cols * width > bar)
		cols--;

	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	for (i = 0; i < n && i < rows * cols; i++) {
		SDL_FRect led;
		int col = i / rows, last = SDL_min(n - col * rows, rows);

		x = cols * width <= bar ? w - (cols - col) * width : w - lw - 2;
		y = h - (last - i % rows) * step;
		led.x = x;
		led.y = y;
		led.w = lw;
		led.h = lh;
		if (led_on(&units[i]))
			SDL_SetRenderDrawColor(r, 255, 0, 0, 255);
		else
			SDL_SetRenderDrawColor(r, 88, 0, 16, 255);
		SDL_RenderFillRect(r, &led);
		if (!names)
			continue;
		SDL_SetRenderDrawColor(r, 160, 160, 160, 255);
		SDL_SetRenderScale(r, letter, letter);
		SDL_RenderDebugText(r, (float)(x + lw + lh) / letter,
				    (float)(y + (lh - 8 * letter) / 2) / letter,
				    units[i].name);
		SDL_SetRenderScale(r, 1, 1);
	}
	free_units(units, n);
}

/* The menu. Everything is placed in dots from its corner; a dot is a whole
 * number of pixels of the window, whatever the mode of the QL is */
#define TEXT_W (COLS * 8)
#define BOX_X 8 /* the boxes, with the background around them */
#define BOX_W (TEXT_W + 16)
#define TITLE_Y 8
#define TITLE_H 20
#define WIN_Y (TITLE_Y + TITLE_H + 8)
#define BAR_H 14
#define ROWS_Y (WIN_Y + BAR_H + 7)
#define ROW_H 12
#define MSG_Y (ROWS_Y + ROWS * ROW_H + 6)
#define WIN_H (MSG_Y + 8 + 6 - WIN_Y)
#define KEYS_Y (WIN_Y + WIN_H + 8)
#define KEYS_H 20
#define TAG_W 34 /* of the square at its left */
#define MENU_W (BOX_W + 2 * BOX_X)
#define MENU_H (KEYS_Y + KEYS_H + 8)

static const SDL_Color black = { 0, 0, 0, 255 }, white = { 255, 255, 255, 255 },
		       red = { 240, 40, 32, 255 }, green = { 32, 216, 80, 255 };

static float menu_x, menu_y;

static void colour(SDL_Renderer *r, SDL_Color c)
{
	SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

static void fill(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c)
{
	SDL_FRect box = { menu_x + x, menu_y + y, w, h };

	colour(r, c);
	SDL_RenderFillRect(r, &box);
}

static void frame(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c)
{
	fill(r, x, y, w, h, c);
	fill(r, x + 1, y + 1, w - 2, h - 2, black);
}

static void stripes(SDL_Renderer *r, int x, int y, int w, int h)
{
	int i;

	for (i = 1; i < h; i += 2)
		fill(r, x, y + i, w, 1, red);
}

static void text(SDL_Renderer *r, int x, int y, SDL_Color c, const char *s)
{
	colour(r, c);
	SDL_RenderDebugText(r, menu_x + x, menu_y + y, s);
}

/* black letters on white */
static void tag(SDL_Renderer *r, int x, int y, const char *s)
{
	fill(r, x, y, (int)strlen(s) * 8 + 8, 10, white);
	text(r, x + 4, y + 1, black, s);
}

/* black with green points */
static void background(SDL_Renderer *r)
{
	static SDL_Texture *points;
	SDL_FRect box = { menu_x, menu_y, MENU_W, MENU_H };

	if (!points) {
		SDL_Surface *s = SDL_CreateSurface(MENU_W, MENU_H,
						   SDL_PIXELFORMAT_RGBA32);
		int x, y;

		if (s) {
			SDL_ClearSurface(s, 0, 0, 0, 1);
			for (y = 0; y < MENU_H; y += 2)
				for (x = y & 2 ? 1 : 0; x < MENU_W; x += 2)
					SDL_WriteSurfacePixel(s, x, y, 24, 128,
							      52, 255);
			points = SDL_CreateTextureFromSurface(r, s);
			SDL_DestroySurface(s);
		}
		if (points)
			SDL_SetTextureScaleMode(points, SDL_SCALEMODE_NEAREST);
	}
	fill(r, 0, 0, MENU_W, MENU_H, black);
	if (points)
		SDL_RenderTexture(r, points, NULL, &box);
}

static void draw_unit(SDL_Renderer *r, int y, const struct unit *u, bool chosen)
{
	char path[COLS + 1];
	const int x = BOX_X + 8;
	int note = u->note ? (int)strlen(u->note) + 1 : 0;

	fit(path, sizeof(path), u->path && !u->empty ? u->path : "(empty)",
	    COLS - 10 - note);
	if (chosen)
		fill(r, x - 4, y - 2, TEXT_W + 8, ROW_H, green);
	text(r, x, y, chosen ? black : red, u->name);
	text(r, x + 10 * 8, y, chosen ? black : white, path);
	if (note)
		text(r, x + 11 * 8 + SDL_utf8strlen(path) * 8, y,
		     chosen ? black : green, u->note);
}

/* the last row: a new drive */
static void draw_add(SDL_Renderer *r, int y, bool chosen)
{
	char line[COLS + 1];
	const int x = BOX_X + 8;

	if (naming)
		SDL_snprintf(line, sizeof(line), "Name and number: %s_",
			     new_name);
	else
		SDL_strlcpy(line, "+ add a drive", sizeof(line));
	if (chosen)
		fill(r, x - 4, y - 2, TEXT_W + 8, ROW_H, green);
	text(r, x, y, chosen ? black : green, line);
}

void mediaMenuDraw(SDL_Renderer *r)
{
	static struct unit units[MAX_UNITS];
	int w, h, n, i;
	float scale;
	char line[COLS + 1];
	const struct blank *blank;
	bool bad;

	if (!is_open)
		return;
	n = get_units(units);
	check_selected(units, n);
	if (selected < first)
		first = selected;
	if (selected >= first + ROWS)
		first = selected - ROWS + 1;

	SDL_GetRenderOutputSize(r, &w, &h);
	scale = SDL_min((float)w / MENU_W, (float)h / MENU_H);
	if (scale > 1)
		scale = (int)scale;
	SDL_SetRenderScale(r, scale, scale);
	menu_x = (int)((w / scale - MENU_W) / 2);
	menu_y = (int)((h / scale - MENU_H) / 2);
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	background(r);

	frame(r, BOX_X, TITLE_Y, BOX_W, TITLE_H, red);
	fill(r, BOX_X + 3, TITLE_Y + 3, 24, TITLE_H - 6, red);
	text(r, BOX_X + 7, TITLE_Y + 6, white, "QL");
	text(r, BOX_X + 36, TITLE_Y + 6, white, "sQLux");
	text(r, BOX_X + 36 + 6 * 8, TITLE_Y + 6, green, "Change Media");

	frame(r, BOX_X, WIN_Y, BOX_W, WIN_H, red);
	stripes(r, BOX_X + 1, WIN_Y + 1, BOX_W - 2, BAR_H);
	tag(r, BOX_X + 3, WIN_Y + 3, "#0 DRIVES");
	fill(r, BOX_X + 1, WIN_Y + BAR_H + 1, BOX_W - 2, 1, red);
	for (i = first; i < n && i < first + ROWS; i++)
		draw_unit(r, ROWS_Y + (i - first) * ROW_H, &units[i],
			  i == selected);
	if (n < first + ROWS)
		draw_add(r, ROWS_Y + (n - first) * ROW_H, n == selected);

	SDL_LockMutex(lock);
	SDL_strlcpy(line, message, sizeof(line));
	bad = message_bad;
	SDL_UnlockMutex(lock);
	if (*line && bad)
		fill(r, BOX_X + 4, MSG_Y - 2, TEXT_W + 8, ROW_H, red);
	text(r, BOX_X + 8, MSG_Y, bad ? white : green, line);

	frame(r, BOX_X, KEYS_Y, BOX_W, KEYS_H, white);
	stripes(r, BOX_X + 1, KEYS_Y + 1, TAG_W, KEYS_H - 2);
	tag(r, BOX_X + 6, KEYS_Y + 5, "#1");
	fill(r, BOX_X + 1 + TAG_W, KEYS_Y + 1, 1, KEYS_H - 2, white);
	blank = selected < n ? blank_for(units[selected].fs) : NULL;
	if (naming)
		SDL_strlcpy(line, "ENTER add, for example FLQ2   ESC cancel",
			    sizeof(line));
	else if (selected == n)
		SDL_strlcpy(line, "ENTER add a drive   ESC close", sizeof(line));
	else
		SDL_snprintf(line, sizeof(line),
			     "ENTER file   %s%sDEL eject   ESC close",
			     blank			  ? blank->key :
			     units[selected].fs >= MAXDEV ? "" :
							    "F folder",
			     blank || units[selected].fs < MAXDEV ? "   " : "");
	text(r, BOX_X + TAG_W + 10, KEYS_Y + 6, white, line);

	SDL_SetRenderScale(r, 1, 1);
	free_units(units, n);
}
