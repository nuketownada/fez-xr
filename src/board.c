/* The block board: see board.h. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "gfx.h"
#include "palette.h"
#include "regview.h"

#define WIDTH    0.84f                   /* metres across: a tile is 5 cm */
#define TILT     0.15f                   /* leaning back, radians */
#define REACH    0.06f                   /* a hand this near the board's face, over a tile, is at it */
#define FLASH_MS 250.0                   /* a block that ran flashes this long, as in FEZ's editor */

static const XrBuzz BUZZ_REACH = { 0.15f, 8 };
static const XrBuzz BUZZ_TAKE  = { 0.50f, 15 };

void board_init(Board *b) {
  memset(b, 0, sizeof *b);
  b->centre = v3(0, -0.14f, -0.70f);     /* straight ahead, in reach, above the rack */
  b->right = v3(1, 0, 0);
  b->up = v3(0, cosf(TILT), -sinf(TILT));
  b->normal = v3(0, sinf(TILT), cosf(TILT));
  b->metres_per_px = WIDTH / BOARD_W;
  b->at[0] = b->at[1] = -1;
}

/* ---------------------------------------------------------------- where the tiles are */

/* A tile's top left corner on the picture: the blocks along the bottom, the pulsers at the right of the row above. */
static void corner(int tile, int *x, int *y) {
  int pulser = tile >= NUM_BLOCKS;
  *x = (pulser ? tile - NUM_BLOCKS + BOARD_W / BOARD_TILE - NUM_PULSERS : tile) * BOARD_TILE;
  *y = BOARD_H - (pulser ? 2 : 1) * BOARD_TILE;
}

V3 board_tile(const Board *b, int tile) {
  int x, y;
  corner(tile, &x, &y);
  float rx = (x + BOARD_TILE / 2 - BOARD_W / 2) * b->metres_per_px, uy = (BOARD_H / 2 - y - BOARD_TILE / 2) * b->metres_per_px;
  return v3_add(b->centre, v3_add(v3_scale(b->right, rx), v3_scale(b->up, uy)));
}

static int tile_at(const Board *b, V3 p) {
  float half = BOARD_TILE * b->metres_per_px / 2;
  for (int i = 0; i < BOARD_TILES; i++) {
    V3 d = v3_sub(p, board_tile(b, i));
    if (fabsf(v3_dot(d, b->right)) <= half && fabsf(v3_dot(d, b->up)) <= half && fabsf(v3_dot(d, b->normal)) <= REACH) return i;
  }
  return -1;
}

/* ---------------------------------------------------------------- the hands */

void board_update(Board *b, Desk *d, const XrHand hands[2]) {
  for (int h = 0; h < 2; h++) {
    const XrHand *hand = &hands[h];
    int was = b->squeezing[h], at = hand->valid ? tile_at(b, hand->pos) : -1;
    b->squeezing[h] = hand->valid && hand->squeeze > (was ? XR_PRESS_OFF : XR_PRESS_ON);
    b->buzz[h].amplitude = 0;
    if (at >= 0 && at != b->at[h] && !b->squeezing[h]) b->buzz[h] = BUZZ_REACH;
    b->at[h] = at;
    if (at < 0 || !b->squeezing[h] || was) continue;
    b->buzz[h] = BUZZ_TAKE;
    if (at < NUM_BLOCKS) while (d->ed.blk != at) tab_editor_text(d, ']');   /* the editor's own "next block", as often as it takes */
    else {
      int reg = REG_BP0 + d->ed.blk;                                         /* the pulsers that run the block, a bit each */
      fez_reg_write(d->synth, reg, fez_reg_read(d->synth, reg) ^ 1 << (at - NUM_BLOCKS));
    }
  }
}

/* ---------------------------------------------------------------- the picture */

/* The code, in FEZ's colours (operations amber, registers cyan, notes green, comments dim), in rows broken where the width
   ends. Returns the rows it takes; with c NULL it only counts. */
static int code(Canvas *c, int x0, int y0, int cols, int most, const char *t, int scale) {
  int row = 0, col = 0, comment = 0;
  while (*t) {
    if (*t == '\n') { row++; col = 0; comment = 0; t++; continue; }
    if (*t == ' ') { col++; t++; continue; }
    char word[BLOCK_SRC_MAX];
    int n = (int)strcspn(t, " \n");
    snprintf(word, sizeof word, "%.*s", n, t);
    if (word[0] == '\\') comment = 1;
    if (col > 0 && col + n > cols) { row++; col = 0; }
    int kind = regview_token_kind(word);
    int ink = comment ? COL_DIM : kind == TOK_OP ? COL_AMB : kind == TOK_REG ? COL_CYN : kind == TOK_NOTE ? COL_GRN : COL_FG;
    if (c && row < most) gfx_text(c, x0 + col * GFX_CELL_W * scale, y0 + row * GFX_CELL_H * scale, word, scale, gfx_colour(ink));
    col += n; t += n;
  }
  return row + (col > 0);
}

static void tile_box(Canvas *c, int tile, int hover, uint32_t fill, uint32_t edge, const char *label, uint32_t ink) {
  int x, y, scale = 4;
  corner(tile, &x, &y);
  gfx_fill(c, x + 3, y + 3, BOARD_TILE - 6, BOARD_TILE - 6, fill);
  for (int i = 3; i < (hover ? 7 : 5); i++) gfx_frame(c, x + i, y + i, BOARD_TILE - 2 * i, BOARD_TILE - 2 * i, hover ? gfx_colour(COL_FG) : edge);
  gfx_text(c, x + (BOARD_TILE - (int)strlen(label) * GFX_CELL_W * scale) / 2, y + (BOARD_TILE - 8 * scale) / 2, label, scale, ink);
}

void board_paint(const Board *b, const Desk *d, uint32_t *pixels) {
  Canvas c = { pixels, BOARD_W, BOARD_H, 0, 0, BOARD_W, BOARD_H };
  const FezSynth *s = d->synth;
  const Editor *e = &d->ed;
  const Block *blk = &s->vm.blocks[e->blk];
  char line[200], label[4];
  gfx_fill(&c, 0, 0, BOARD_W, BOARD_H, gfx_colour(COL_BG));
  gfx_frame(&c, 0, 0, BOARD_W, BOARD_H, gfx_colour(COL_LINE));

  /* 1) the code, as the editor has it: large, or smaller if it is long */
  int scale = 3, width = BOARD_W - 32, height = BOARD_TEXT_H - 24;
  if (code(NULL, 0, 0, width / (GFX_CELL_W * scale), 0, e->text[e->blk], scale) * GFX_CELL_H * scale > height) scale = 2;
  int most = height / (GFX_CELL_H * scale);
  if (code(&c, 16, 12, width / (GFX_CELL_W * scale), most, e->text[e->blk], scale) > most)
    gfx_text(&c, BOARD_W - 160, BOARD_TEXT_H - 20, "... MORE BELOW", 2, gfx_colour(COL_AMB));
  if (!e->text[e->blk][0]) gfx_text(&c, 16, 12, "EMPTY", 3, gfx_colour(COL_DIM));

  /* 2) how the block is, left of the pulsers: its size, and what is wrong if anything is */
  snprintf(line, sizeof line, "B%X  %d/%d SLOTS", e->blk, blk->c.count, BLOCK_SLOTS);
  gfx_text(&c, 16, BOARD_TEXT_H + 8, line, 3, gfx_colour(COL_FG));
  char why[80];
  vm_fault_text(blk, why, sizeof why);
  int ink = COL_RED;
  if (blk->halted) snprintf(line, sizeof line, "HALTED: %s", why);
  else if (!blk->c.ok) snprintf(line, sizeof line, "ERR %s", blk->c.err);
  else if (strcmp(e->text[e->blk], blk->src) != 0) { snprintf(line, sizeof line, "CHANGES NOT APPLIED"); ink = COL_AMB; }
  else if (blk->c.count && !s->mem[REG_BP0 + e->blk]) { snprintf(line, sizeof line, "NO PULSER RUNS IT"); ink = COL_DIM; }
  else line[0] = '\0';
  gfx_text(&c, 16, BOARD_TEXT_H + 38, line, 2, gfx_colour(ink));

  /* 3) the tiles */
  for (int i = 0; i < BOARD_TILES; i++) {
    int hover = b->at[0] == i || b->at[1] == i, x, y;
    if (i >= NUM_BLOCKS) {
      int p = i - NUM_BLOCKS, runs = s->mem[REG_BP0 + e->blk] >> p & 1;
      snprintf(label, sizeof label, "P%d", p & 3);
      tile_box(&c, i, hover, gfx_colour(runs ? COL_MAG : COL_PNL), gfx_colour(COL_LINE), label,
               gfx_colour(runs ? COL_BG : s->pulsers[p].on ? COL_FG : COL_DIM));
      continue;
    }
    const Block *k = &s->vm.blocks[i];
    int sel = i == e->blk;
    double age = d->now_ms - e->flash_at[i], flash = e->flash_at[i] > 0 && age < FLASH_MS ? 1 - age / FLASH_MS : 0;
    snprintf(label, sizeof label, "%X", i & 15);
    tile_box(&c, i, hover, gfx_mix(gfx_colour(sel ? COL_AMBD : COL_PNL), gfx_colour(COL_MAG), flash * 0.7),
             gfx_mix(gfx_colour(sel ? COL_AMB : k->halted ? COL_RED : COL_LINE), gfx_colour(COL_MAG), flash), label,
             gfx_colour(sel ? COL_AMB : k->halted ? COL_RED : k->c.count ? COL_FG : COL_DIM));
    corner(i, &x, &y);
    if (strcmp(e->text[i], k->src) != 0) gfx_fill(&c, x + BOARD_TILE - 16, y + 9, 7, 7, gfx_colour(COL_AMB));
    if (s->mem[REG_BP0 + i]) gfx_fill(&c, x + BOARD_TILE - 16, y + BOARD_TILE - 16, 7, 7, gfx_colour(COL_CYN));
  }
}

void board_draw(const Board *b, Scene *sc, int which, const uint32_t *pixels) {
  scene_panel(sc, which, pixels, b->centre, v3_scale(b->right, WIDTH / 2), v3_scale(b->up, BOARD_H * b->metres_per_px / 2));
}
