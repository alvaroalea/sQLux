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

#include "emudisk.h"
#include "mdv.h"
#include "media.h"
#include "trump.h"

#define MAX_UNITS (MAXDEV * 8 + MDV_MAX_DRIVES + TRUMP_DRIVES)
/* in place of the index in qdevs[] */
#define FS_TAPE MAXDEV /* options MDV1 and MDV2 */
#define FS_TRUMP (MAXDEV + 1)
#define ROWS 12 /* drives seen at once */
#define COLS 60 /* width of the menu, in characters */

struct unit {
	int fs, drive;
	char name[24];
	char *path; /* of the last medium */
	bool empty;
	const char *note; /* after the path, or NULL */
};

static SDL_Window *main_window;
static SDL_Mutex *lock;

/* the request; path and message are protected by the lock */
static SDL_AtomicInt request;
static enum { CHANGE, ADD, REMOVE } req_what;
static int req_fs, req_drive;
static char *req_path; /* ADD: the name, without the number */
static int new_fs = -1, new_drive; /* unit to select, if not -1 */
static bool added[MAXDEV][8]; /* not from the .ini: they can be removed */
static char message[COLS + 1];
static bool message_bad;

/* only the host thread */
static bool is_open;
static int selected, first;
static bool naming; /* writing the name of a new unit */
static char new_name[MEDIA_NAME_LEN + 2];

/* of the drive whose dialog is open */
static SDL_AtomicInt dialog_open;
static int dialog_fs, dialog_drive;

void mediaInit(SDL_Window *window)
{
	main_window = window;
	lock = SDL_CreateMutex();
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
/* the emulator thread                                                */

static void unit_name(char *s, size_t size, int fs, int drive)
{
	SDL_snprintf(s, size, "%s%d",
		     fs == FS_TAPE  ? "MDV" :
		     fs == FS_TRUMP ? "FLP" :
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
	return qdevs[fs].qname && qdevs[fs].Present[drive] &&
			       qdevs[fs].Where[drive] == 1 ?
		       qdevs[fs].mountPoints[drive] :
		       NULL;
}

static const char *change(int fs, int drive, const char *path)
{
	int i, k;

	if (path) {
		const char *now = image_in(fs, drive);

		if (now && mediaSameFile(now, path))
			return NULL;
		for (i = 0; i <= FS_TRUMP; i++)
			for (k = 0; k < (i == FS_TAPE  ? MDV_MAX_DRIVES :
					 i == FS_TRUMP ? TRUMP_DRIVES :
							 8);
			     k++) {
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
	return MdvChangeMedium(fs, drive, path);
}

static void serve_change(void)
{
	const char *bad = change(req_fs, req_drive, req_path);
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
				units[n - 1].note = "(after CTRL F12)";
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
		ask(CHANGE, dialog_fs, dialog_drive, *files);
	SDL_SetAtomicInt(&dialog_open, 0);
}

static void choose(const struct unit *u, bool folder)
{
	char *start = NULL, *end;

	if (SDL_GetAtomicInt(&dialog_open))
		return;
	if (folder && u->fs >= MAXDEV) {
		say("this drive can not have a folder", true);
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
	SDL_SetAtomicInt(&dialog_open, 1);
	say("", false);
	if (folder)
		SDL_ShowOpenFolderDialog(dialog_done, NULL, main_window, start,
					 false);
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
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		if (n) {
			choose(&units[selected], false);
		} else {
			naming = true;
			new_name[0] = 0;
			say("", false);
		}
		break;
	case SDLK_C:
	case SDLK_F:
		if (n)
			choose(&units[selected], true);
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

static void text(SDL_Renderer *r, float x, int row, const char *s)
{
	SDL_RenderDebugText(r, x, 8 + row * 12, s);
}

void mediaMenuDraw(SDL_Renderer *r)
{
	static struct unit units[MAX_UNITS];
	const int width = (COLS + 2) * 8, height = (ROWS + 7) * 12 + 8;
	int w, h, lw, lh, n, i;
	float scale;
	SDL_RendererLogicalPresentation mode;
	SDL_FRect box;
	char line[COLS + 1], msg[COLS + 1];
	bool bad;

	if (!is_open)
		return;
	n = get_units(units);
	check_selected(units, n);
	if (selected < first)
		first = selected;
	if (selected >= first + ROWS)
		first = selected - ROWS + 1;

	/* in pixels of the window, to have sharp letters */
	SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode);
	SDL_SetRenderLogicalPresentation(r, 0, 0,
					 SDL_LOGICAL_PRESENTATION_DISABLED);
	SDL_GetRenderOutputSize(r, &w, &h);
	scale = SDL_min((float)w / width, (float)h / height);
	if (scale > 1)
		scale = (int)scale;
	SDL_SetRenderScale(r, scale, scale);

	box.w = width;
	box.h = height;
	box.x = (int)((w / scale - width) / 2);
	box.y = (int)((h / scale - height) / 2);
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(r, 0, 0, 64, 255);
	SDL_RenderFillRect(r, &box);
	SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
	SDL_RenderRect(r, &box);

	/* text() is relative to the box */
	{
		SDL_Rect view = { (int)box.x, (int)box.y, width, height };
		SDL_SetRenderViewport(r, &view);
	}
	text(r, 8, 0, "CHANGE MEDIA");
	for (i = first; i <= n && i < first + ROWS; i++) {
		char path[COLS + 1];

		if (i == n) {
			if (naming)
				SDL_snprintf(line, sizeof(line),
					     "> Name and number: %s_", new_name);
			else
				SDL_snprintf(line, sizeof(line),
					     "%c + add a drive",
					     i == selected ? '>' : ' ');
			if (i == selected)
				SDL_SetRenderDrawColor(r, 255, 255, 0, 255);
			else
				SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
			text(r, 8, 2 + i - first, line);
			break;
		}
		fit(path, sizeof(path),
		    units[i].path && !units[i].empty ? units[i].path :
						       "(empty)",
		    COLS - 10 -
			    (units[i].note ? strlen(units[i].note) + 1 : 0));
		SDL_snprintf(line, sizeof(line), "%c %-7s %s %s",
			     i == selected ? '>' : ' ', units[i].name, path,
			     units[i].note ? units[i].note : "");
		if (i == selected)
			SDL_SetRenderDrawColor(r, 255, 255, 0, 255);
		else
			SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
		text(r, 8, 2 + i - first, line);
	}
	SDL_LockMutex(lock);
	SDL_strlcpy(msg, message, sizeof(msg));
	bad = message_bad;
	SDL_UnlockMutex(lock);
	if (bad)
		SDL_SetRenderDrawColor(r, 255, 128, 128, 255);
	else
		SDL_SetRenderDrawColor(r, 128, 255, 128, 255);
	text(r, 8, ROWS + 3, msg);
	SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
	text(r, 8, ROWS + 5,
	     naming	   ? "ENTER add, for example FLQ2   ESC cancel" :
	     selected == n ? "ENTER add a drive   ESC close" :
	     units[selected].fs >= MAXDEV ?
			     "ENTER file   DEL eject   ESC close" :
			     "ENTER file   F folder   DEL eject   ESC close");

	SDL_SetRenderViewport(r, NULL);
	SDL_SetRenderScale(r, 1, 1);
	SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
	SDL_SetRenderLogicalPresentation(r, lw, lh, mode);
	free_units(units, n);
}
