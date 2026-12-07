/* Text in rows, for the pages fez-xr draws on the panel with FEZ's own font (gfx.h). */
#ifndef FEZXR_TEXT_H
#define FEZXR_TEXT_H
#include "gfx.h"

/* Draw s in rows no wider than `width` pixels, broken at spaces and at newlines. Returns the rows it took. With c NULL
   nothing is drawn: it only counts. */
int text_wrapped(Canvas *c, int x, int y, int width, const char *s, int scale, uint32_t colour);

#endif
