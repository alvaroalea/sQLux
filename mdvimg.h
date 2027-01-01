/*
 * SPDX-License-Identifier: Zlib
 *
 * Microdrive cartridge image files, seen as up to 255 sectors of 512 bytes
 * addressed by their sector number. Used by the native disk driver (QDisk.c);
 * the bit level microdrives are in mdv.c.
 */

#ifndef MDVIMG_H
#define MDVIMG_H

#include <stdint.h>

#define MDVIMG_SECTORS 255

enum mdvimg_format { MDVIMG_QLAY, MDVIMG_MDI, MDVIMG_DUMP };

struct mdvimg {
	enum mdvimg_format format;
	int recsize; /* bytes of the file taken by each sector */
	int o_hdr, o_blk, o_data; /* offsets of its parts in them */
	int32_t pos[MDVIMG_SECTORS]; /* where each sector is, -1 if missing */
	int sectors; /* highest sector number present, plus one */
	uint8_t name[10];
	uint8_t rnd[2]; /* random number given by FORMAT */
};

/* 1 if FD is a cartridge image, 0 if it is something else, -1 on error */
int mdvimg_open(int fd, struct mdvimg *img);
int mdvimg_read(int fd, const struct mdvimg *img, int sector, void *data);
/* write the 512 bytes of a sector that holds BLOCK of FILE */
int mdvimg_write(int fd, const struct mdvimg *img, int sector,
		 const void *data, int file, int block);
const char *mdvimg_format_name(const struct mdvimg *img);

#endif /* MDVIMG_H */
