/*
 * SPDX-License-Identifier: Zlib
 *
 * Microdrive cartridge image files. Three formats are known, they are told
 * apart by their contents and not by the file name:
 *
 * QLAY (.mdv), 686 bytes per sector, 174930 for the usual 255:
 *	 0 preamble (12)
 *	12 sector header: $FF, number, medium name (10), random (2), checksum
 *	28 preamble (12)
 *	40 block header: file, block, checksum
 *	44 preamble (8)
 *	52 data (512), checksum
 *	566 filler (120)
 * The sectors can be in any order.
 *
 * MDI (Martin Head's driver), 534 bytes per sector: the same without the
 * preambles and the filler, in the order of the sector numbers. The sectors
 * that the cartridge does not have are there without the $FF.
 *
 * Mdv*Dump (Q-emulator), a header of 46 bytes, that has the offsets and
 * sizes of everything, and then 528 (version 1) or 530 (version 2) bytes per
 * sector: headers without checksums and data, with a checksum in version 2.
 *
 * The checksums are $0F0F plus all the bytes, low byte first, but in the
 * Mdv*Dump files the high byte is the first. They are written, but not
 * checked when reading: there are many images around with wrong ones.
 */

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "mdvimg.h"

#define SECTOR 512
#define QLAY_SECTOR 686
#define MDI_SECTOR 534
#define DUMP_HEADER 46
#define MAX_RECORD 1024
#define MAX_IMAGE (256 * 1024)

static int read_at(int fd, off_t pos, uint8_t *p, int n)
{
	if (lseek(fd, pos, SEEK_SET) < 0)
		return -1;
	while (n > 0) {
		int r = read(fd, p, n);

		if (r <= 0)
			return -1;
		p += r;
		n -= r;
	}
	return 0;
}

static int write_at(int fd, off_t pos, const uint8_t *p, int n)
{
	if (lseek(fd, pos, SEEK_SET) < 0)
		return -1;
	while (n > 0) {
		int r = write(fd, p, n);

		if (r <= 0)
			return -1;
		p += r;
		n -= r;
	}
	return 0;
}

static int be16(const uint8_t *p)
{
	return p[0] << 8 | p[1];
}

static unsigned checksum(const uint8_t *p, int n)
{
	unsigned sum = 0x0f0f;

	while (n-- > 0)
		sum += *p++;
	return sum & 0xffff;
}

static void put_checksum(uint8_t *p, int n)
{
	unsigned sum = checksum(p, n);

	p[n] = sum;
	p[n + 1] = sum >> 8;
}

int mdvimg_open(int fd, struct mdvimg *img)
{
	uint8_t *file;
	int good[MDVIMG_SECTORS] = { 0 };
	int records, base = 0, i, ret = 0;
	off_t size = lseek(fd, 0, SEEK_END);

	if (size < MDI_SECTOR || size > MAX_IMAGE)
		return 0;
	file = malloc(size);
	if (!file)
		return -1;
	if (read_at(fd, 0, file, size) < 0) {
		free(file);
		return -1;
	}

	memset(img, 0, sizeof(*img));
	if (!memcmp(file, "Mdv*Dump", 8)) {
		img->format = MDVIMG_DUMP;
		base = be16(file + 12) ? -1 : be16(file + 14);
		img->recsize = be16(file + 16);
		img->o_data = be16(file + 40);
		img->o_hdr = be16(file + 42);
		img->o_blk = be16(file + 44);
		if (base < DUMP_HEADER || img->recsize > MAX_RECORD ||
		    img->o_data + SECTOR > img->recsize ||
		    img->o_hdr + 14 > img->recsize ||
		    img->o_blk + 2 > img->recsize)
			goto out;
		/* there can be other things after the sectors */
		records = (size - base) / img->recsize;
		if (records > file[18])
			records = file[18];
	} else if (size % QLAY_SECTOR == 0) {
		img->format = MDVIMG_QLAY;
		img->recsize = QLAY_SECTOR;
		img->o_hdr = 12;
		img->o_blk = 40;
		img->o_data = 52;
		records = size / QLAY_SECTOR;
	} else if (size % MDI_SECTOR == 0) {
		img->format = MDVIMG_MDI;
		img->recsize = MDI_SECTOR;
		img->o_hdr = 0;
		img->o_blk = 16;
		img->o_data = 20;
		records = size / MDI_SECTOR;
	} else
		goto out;

	for (i = 0; i < MDVIMG_SECTORS; i++)
		img->pos[i] = -1;
	for (i = 0; i < records; i++) {
		int32_t pos = base + i * img->recsize;
		const uint8_t *h = file + pos + img->o_hdr;
		int n = h[1], ok;

		if (h[0] != 0xff || n >= MDVIMG_SECTORS)
			continue;
		ok = img->format == MDVIMG_DUMP ||
		     checksum(h, 14) == (unsigned)(h[14] | h[15] << 8);
		/* if a number is repeated take the first good one */
		if (img->pos[n] >= 0 && good[n] >= ok)
			continue;
		img->pos[n] = pos;
		good[n] = ok;
		if (n >= img->sectors)
			img->sectors = n + 1;
		if (n == 0)
			memcpy(img->name, h + 2, sizeof(img->name));
			memcpy(img->rnd, h + 12, sizeof(img->rnd));
	}

	/* sector 0 has the map, that starts with its own entry */
	if (img->pos[0] >= 0 && file[img->pos[0] + img->o_data] == 0xf8)
		ret = 1;
out:
	free(file);
	return ret;
}

int mdvimg_read(int fd, const struct mdvimg *img, int sector, void *data)
{
	if (sector < 0 || sector >= MDVIMG_SECTORS || img->pos[sector] < 0)
		return -1;
	return read_at(fd, (off_t)img->pos[sector] + img->o_data, data, SECTOR);
}

int mdvimg_write(int fd, const struct mdvimg *img, int sector,
		 const void *data, int file, int block)
{
	uint8_t rec[MAX_RECORD], old[MAX_RECORD];

	if (sector < 0 || sector >= MDVIMG_SECTORS || img->pos[sector] < 0)
		return -1;
	if (read_at(fd, img->pos[sector], rec, img->recsize) < 0)
		return -1;
	memcpy(old, rec, img->recsize);

	memcpy(rec + img->o_data, data, SECTOR);
	/* the header of the map is $8000 or $F800, it is left as it was */
	if (sector != 0) {
		rec[img->o_blk] = file;
		rec[img->o_blk + 1] = block;
	}
	if (img->format != MDVIMG_DUMP) {
		put_checksum(rec + img->o_blk, 2);
		put_checksum(rec + img->o_data, SECTOR);
	} else if (img->o_data + SECTOR + 2 <= img->recsize) {
		unsigned sum = checksum(rec + img->o_data, SECTOR);

		rec[img->o_data + SECTOR] = sum >> 8;
		rec[img->o_data + SECTOR + 1] = sum;
	}

	if (!memcmp(old, rec, img->recsize))
		return 0;
	return write_at(fd, img->pos[sector], rec, img->recsize);
}

const char *mdvimg_format_name(const struct mdvimg *img)
{
	switch (img->format) {
	case MDVIMG_QLAY:
		return "QLAY";
	case MDVIMG_MDI:
		return "MDI";
	default:
		return "Mdv*Dump";
	}
}
