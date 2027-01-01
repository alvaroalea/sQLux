/*
 * SPDX-License-Identifier: Zlib
 *
 * Change of the media (disk images, cartridges, directories) while the QL is
 * running: see media.c
 */

#ifndef MEDIA_H
#define MEDIA_H

#include <stdbool.h>
#include <SDL3/SDL.h>

void mediaInit(SDL_Window *window);

/* The units of the menu, as the index in qdevs[] or one of these (MAXDEV is
 * in emudisk.h) */
#define FS_TAPE MAXDEV /* options MDV1 and MDV2 */
#define FS_TRUMP (MAXDEV + 1)
#define FS_QUBIDE (MAXDEV + 2)
#define FS_KINDS (MAXDEV + 3)

/* A disk works: its LED is on for a while. For the units where no signal of
 * the hardware gives it. Any thread */
void mediaUsed(int fs, int drive);

/* host thread. Both draw in pixels of the window, without a logical
 * presentation */
/* The LEDs of the drives, if there is room at the right of PICTURE, which is
 * the screen of the QL */
void mediaLedsDraw(SDL_Renderer *renderer, const SDL_FRect *picture);

/* the menu */
bool mediaMenuIsOpen(void);
void mediaMenuToggle(void);
void mediaMenuKey(SDL_Keycode sym);
void mediaMenuDraw(SDL_Renderer *renderer);

/* emulator thread: serves what the menu has asked, between two instructions */
void mediaServe(void);

/* QL_files.c, emulator thread. PATH is NULL to leave the drive empty. Returns
 * what is wrong, and then nothing has changed, or NULL */
const char *MdvChangeMedium(int fs, int drive, const char *path);

int mediaSameFile(const char *a, const char *b);

/* Units that did not exist when the emulator started. NAME has 2 to
 * MEDIA_NAME_LEN capital letters. MdvAddUnit() returns as the one above */
#define MEDIA_NAME_LEN 8
const char *MdvAddUnit(const char *name, int drive, int *fs);
const char *MdvRemoveUnit(int fs, int drive);

/* start-up: the drives NAMEn belong to the interface WHO, not to the emulator */
void mediaReserve(const char *name, const char *who);
const char *mediaReservedBy(const char *name);

/* QDisk.c. The identity of a medium, as the QL can see it */
#define MEDIUM_ID_LEN 48
const char *QDiskIdentify(const char *path, unsigned char id[MEDIUM_ID_LEN]);
void QDiskRemove(int fs, int drive);

#endif /* MEDIA_H */
