// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2005-2014 Simon Howard (w_file_stdc.c, Chocolate Doom)
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// doomgeneric's stdio WAD file class, used in place of w_file_stdc.c, with
// one addition: with -kwmapwad the whole WAD is read into memory when opened
// and handed to w_wad.c as a "mapped" file, so lumps are used in place and the
// game reads no file while it plays. The pisco build needs it: each of its
// reads is a round trip to kwwasi in the guest, slow while emulated programs
// keep the guest's CPU busy.
#include <stdio.h>
#include <stdlib.h>

#include "m_argv.h"
#include "m_misc.h"
#include "w_file.h"
#include "z_zone.h"

typedef struct {
	wad_file_t wad;
	FILE *fstream;
} stdc_wad_file_t;

extern wad_file_class_t stdc_wad_file;

static wad_file_t *W_StdC_OpenFile(char *path) {
	FILE *fstream = fopen(path, "rb");
	if (fstream == NULL) return NULL;
	stdc_wad_file_t *result = Z_Malloc(sizeof(stdc_wad_file_t), PU_STATIC, 0);
	result->wad.file_class = &stdc_wad_file;
	result->wad.mapped = NULL;
	result->wad.length = M_FileLength(fstream);
	result->fstream = fstream;
	if (M_CheckParm("-kwmapwad")) {
		byte *all = malloc(result->wad.length);
		if (all && fread(all, 1, result->wad.length, fstream) == result->wad.length) result->wad.mapped = all;
		else free(all);
	}
	return &result->wad;
}

static void W_StdC_CloseFile(wad_file_t *wad) {
	stdc_wad_file_t *stdc_wad = (stdc_wad_file_t *)wad;
	free(stdc_wad->wad.mapped);
	fclose(stdc_wad->fstream);
	Z_Free(stdc_wad);
}

size_t W_StdC_Read(wad_file_t *wad, unsigned int offset, void *buffer, size_t buffer_len) {
	stdc_wad_file_t *stdc_wad = (stdc_wad_file_t *)wad;
	fseek(stdc_wad->fstream, offset, SEEK_SET);
	return fread(buffer, 1, buffer_len, stdc_wad->fstream);
}

wad_file_class_t stdc_wad_file = {
	W_StdC_OpenFile,
	W_StdC_CloseFile,
	W_StdC_Read,
};
