/* Text in rows: see text.h. */
#include <stdio.h>
#include <string.h>
#include "text.h"

int text_wrapped(Canvas *c, int x, int y, int width, const char *s, int scale, uint32_t colour) {
  char row[256];
  int most = width / (GFX_CELL_W * scale), rows = 0;                /* characters in a row */
  if (most > (int)sizeof row - 1) most = (int)sizeof row - 1;
  while (*s) {
    int n = (int)strcspn(s, "\n");                                 /* the line, then as much of it as fits, up to a space */
    if (n > most) { n = most; while (n > 0 && s[n] != ' ') n--; if (n == 0) n = most; }
    snprintf(row, sizeof row, "%.*s", n, s);
    if (c) gfx_text(c, x, y + rows * GFX_CELL_H * scale, row, scale, colour);
    rows++;
    s += n;
    if (*s == '\n') s++;
    else while (*s == ' ') s++;
  }
  return rows;
}
