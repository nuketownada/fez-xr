/* Changes to a patch, as text: see changes.h. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>                     /* strcasecmp */
#include "changes.h"
#include "regview.h"

#define TMBITS_DEFAULT 0x5ac3            /* TMBITS lives outside the registers, with a default of its own (FEZ's patchfile.c) */

/* ---------------------------------------------------------------- reading */

typedef struct { Changes *ch; FezSynth *s; char *err; int cap, line; } Reader;

/* Say what is wrong with the line being read. Always 0, so that a reader can `return wrong(...)`. */
static int wrong(Reader *r, const char *fmt, ...) {
  int n = snprintf(r->err, (size_t)r->cap, "line %d: ", r->line);
  va_list ap;
  va_start(ap, fmt);
  if (n < r->cap) vsnprintf(r->err + n, (size_t)(r->cap - n), fmt, ap);
  va_end(ap);
  return 0;
}

/* A register a person can see, by name in any case. 1 if there is one. */
static int find_reg(const char *name, RegEntry *out) {
  static RegEntry list[NUM_REGS];
  int n = regview_list(list, NUM_REGS);
  for (int i = 0; i < n; i++) if (!strcasecmp(list[i].name, name)) { *out = list[i]; return 1; }
  return 0;
}

/* A value: a whole number (with a minus too, as patch files have), or a note or number as a block spells it. FEZ's own compiler
   reads those. */
static int read_value(const char *word, int *value) {
  char *end;
  long v = strtol(word, &end, 10);
  if (end != word && !*end) { *value = v < -32768 ? -32768 : v > 32767 ? 32767 : (int)v; return 1; }
  int kind = regview_token_kind(word);
  static Compiled c;
  if (kind != TOK_NOTE && kind != TOK_NUM) return 0;
  vm_compile(&c, word, BLOCK_SLOTS);
  if (!c.ok || c.count != 1 || c.slots[0].is_op) return 0;
  *value = c.slots[0].value;
  return 1;
}

/* Where a change goes in the list: over an earlier one of the same thing (the last line wins), or at the end. */
static Change *place(Reader *r, int kind, int which, int dst) {
  Changes *ch = r->ch;
  int i = 0;
  while (i < ch->n && !(ch->c[i].kind == kind && ch->c[i].which == which && ch->c[i].dst == dst)) i++;
  if (i == CHANGES_MAX) { wrong(r, "too many changes at once"); return NULL; }
  if (i == ch->n) ch->n++;
  memset(&ch->c[i], 0, sizeof ch->c[i]);
  ch->c[i].kind = kind; ch->c[i].which = which; ch->c[i].dst = dst;
  return &ch->c[i];
}

static int add_reg(Reader *r, int addr, int value) {
  Change *c = place(r, CHANGE_REG, addr, 0);
  if (!c) return 0;
  c->value = value; c->was = fez_reg_read(r->s, addr);
  return 1;
}

static int read_reg(Reader *r, const char *name, const char *word, int remove) {
  RegEntry e;
  int value;
  if (!find_reg(name, &e)) return wrong(r, "there is no register %s that a patch can set", name);
  if (e.addr == REG_LEVEL) return wrong(r, "the master volume is set with a level line");
  if (e.ro) return wrong(r, "%s is read only", e.name);
  if (remove) {
    static int16_t def[NUM_REGS];
    if (e.wo) return wrong(r, "%s has no default to go back to", e.name);
    memset(def, 0, sizeof def);
    fez_default_registers(def);
    value = e.addr == REG_TMBITS ? (int16_t)TMBITS_DEFAULT : def[e.addr];
  } else if (!read_value(word, &value)) return wrong(r, "%s is not a value for %s", word[0] ? word : "nothing", e.name);
  return add_reg(r, e.addr, value);
}

static int find_route(const FezSynth *s, int src, int dst) {
  for (int i = 0; i < s->nroutes; i++) if (s->routes[i].src == src && s->routes[i].dst == dst) return i;
  return -1;
}

static int read_route(Reader *r, const char *from, const char *to, const char *word, int remove) {
  RegEntry e;
  int src = fez_source_index(from), weight = 0;
  if (src < 1) return wrong(r, "%s is not a source of the matrix", from);
  if (!find_reg(to, &e) || r->s->param_index[e.addr] < 0 || e.addr == REG_GATE) return wrong(r, "%s is not a destination of the matrix", to);
  int at = find_route(r->s, src, e.addr);
  if (remove && at < 0) return wrong(r, "there is no route from %s to %s to remove", from, to);
  if (!remove && !read_value(word, &weight)) return wrong(r, "the route from %s to %s needs a weight", from, to);
  Change *c = place(r, CHANGE_ROUTE, src, e.addr);
  if (!c) return 0;
  c->remove = remove; c->value = weight; c->had = at >= 0; c->was = at >= 0 ? r->s->routes[at].w : 0;
  return 1;
}

/* "block 3" or "remove block 3". *p is after its line, and is moved on past the source's lines. */
static int read_block(Reader *r, const char *word, const char **p, int remove) {
  char *end;
  long b = strtol(word, &end, 10);
  if (end == word || *end || b < 0 || b >= NUM_BLOCKS) return wrong(r, "blocks are 0 to %d, not %s", NUM_BLOCKS - 1, word);
  Change *c = place(r, CHANGE_BLOCK, (int)b, 0);
  if (!c) return 0;
  char *src = r->ch->src[b];
  int n = 0, first = r->line;
  src[0] = '\0';
  c->remove = remove;
  if (remove) return 1;
  while (**p == '>') {
    const char *t = *p + ((*p)[1] == ' ' ? 2 : 1);
    int len = (int)strcspn(t, "\n");
    if (n + len + 2 > BLOCK_SRC_MAX) return wrong(r, "block %ld has more text than the %d characters a block has room for", b, BLOCK_SRC_MAX - 2);
    if (n) src[n++] = '\n';
    memcpy(src + n, t, (size_t)len);
    n += len; src[n] = '\0';
    *p = t + len + (t[len] == '\n');
    r->line++;
  }
  if (!n) return wrong(r, "block %ld has no source: its lines begin with \"> \" (to empty it: remove block %ld)", b, b);
  static Compiled comp;
  vm_compile(&comp, src, BLOCK_SLOTS);
  if (!comp.ok) {
    char token[64] = "";
    if (comp.err_pos >= 0) sscanf(src + comp.err_pos, "%63s", token);
    r->line = first;
    return wrong(r, "block %ld does not compile: %s%s%s", b, comp.err, token[0] ? ", at the token " : "", token);
  }
  return 1;
}

/* One line, already cut into words (w[0] is the first; those that are not there are ""). */
static int read_line(Reader *r, char w[6][64], const char **p) {
  int remove = !strcmp(w[0], "remove"), v[4] = { 0 };
  char (*a)[64] = w + remove;                                      /* the line without "remove" */
  if (!strcmp(a[0], "reg")) return read_reg(r, a[1], a[2], remove);
  if (!strcmp(a[0], "route")) return read_route(r, a[1], a[2], a[3], remove);
  if (!strcmp(a[0], "block")) return read_block(r, a[1], p, remove);
  if (remove) return wrong(r, "only a reg, a route or a block can be removed, not %s", a[0]);
  if (!strcmp(w[0], "pulser")) {
    if (strcmp(w[2], "on") || strcmp(w[4], "rate") || !read_value(w[1], &v[0]) || !read_value(w[3], &v[1]) || !read_value(w[5], &v[2])
        || v[0] < 0 || v[0] >= NUM_PULSERS) return wrong(r, "a pulser's line is: pulser 0 on 1 rate 120 (pulsers 0 to %d)", NUM_PULSERS - 1);
    if (v[2] < PRATE_MIN || v[2] > PRATE_MAX) return wrong(r, "a pulser's rate is %d to %d pulses a minute, not %d", PRATE_MIN, PRATE_MAX, v[2]);
    Change *c = place(r, CHANGE_PULSER, v[0], 0);
    if (!c) return 0;
    c->on = v[1] != 0; c->value = v[2];
    c->was_on = r->s->pulsers[v[0]].on; c->was = fez_reg_read(r->s, REG_PRATE0 + v[0]);
    return 1;
  }
  if (!strcmp(w[0], "level")) {
    if (!read_value(w[1], &v[0]) || v[0] < 0) return wrong(r, "the level is 0 to 32767");
    Change *c = place(r, CHANGE_LEVEL, 0, 0);
    if (!c) return 0;
    c->value = v[0]; c->was = r->s->master_level;
    return 1;
  }
  if (!strcmp(w[0], "ca") || !strcmp(w[0], "lz")) {                /* several registers on one line: only those that differ */
    static const int CA[] = { REG_CARULE, REG_CAROW, REG_CATAP, REG_CATRIG }, LZ[] = { REG_LZRATE, REG_LZRHO, REG_LZTRIG };
    int ca = w[0][0] == 'c', n = ca ? 4 : 3;
    for (int i = 0; i < n; i++) if (!read_value(w[i + 1], &v[i])) return wrong(r, "%s has %d numbers", w[0], n);
    for (int i = 0; i < n; i++) {
      int addr = ca ? CA[i] : LZ[i];
      if (v[i] != fez_reg_read(r->s, addr) && !add_reg(r, addr, v[i])) return 0;
    }
    return 1;
  }
  return wrong(r, "%s is not a line of a patch", w[0]);
}

int changes_read(Changes *ch, FezSynth *s, const char *text, char *err, int cap) {
  Reader r = { ch, s, err, cap, 0 };
  ch->n = 0;
  err[0] = '\0';
  for (const char *p = text; *p; ) {
    char line[256], w[6][64];
    int len = (int)strcspn(p, "\n");
    snprintf(line, sizeof line, "%.*s", len, p);
    p += len + (p[len] == '\n');
    r.line++;
    memset(w, 0, sizeof w);
    if (sscanf(line, "%63s %63s %63s %63s %63s %63s", w[0], w[1], w[2], w[3], w[4], w[5]) < 1 || w[0][0] == '#') continue;
    if (!read_line(&r, w, &p)) return 0;
  }
  /* the matrix has only so many places */
  int routes = s->nroutes;
  for (int i = 0; i < ch->n; i++) if (ch->c[i].kind == CHANGE_ROUTE) routes += ch->c[i].remove ? -1 : !ch->c[i].had;
  if (routes > MAX_ROUTES) { snprintf(err, (size_t)cap, "that makes %d routes, and the matrix has room for %d", routes, MAX_ROUTES); return 0; }
  return 1;
}

/* ---------------------------------------------------------------- putting them in */

void changes_apply(const Changes *ch, FezSynth *s) {
  /* 1) routes that go, first, so that there is room for the new ones */
  for (int i = 0; i < ch->n; i++)
    if (ch->c[i].kind == CHANGE_ROUTE && ch->c[i].remove) fez_remove_route(s, find_route(s, ch->c[i].which, ch->c[i].dst));
  /* 2) the rest */
  for (int i = 0; i < ch->n; i++) {
    const Change *c = &ch->c[i];
    unsigned fault = 0;
    switch (c->kind) {
      case CHANGE_REG: fez_reg_write(s, c->which, c->value); break;
      case CHANGE_PULSER:
        /* One that was off starts with a pulse at once, not after a whole period: as much time as the slowest rate needs has
           passed. (FEZ goes by the rate of the tick before, so the new rate's period might not be enough.) */
        if (c->on && !s->pulsers[c->which].on) s->pulsers[c->which].acc = 60000.0 / PRATE_MIN;
        s->pulsers[c->which].on = c->on;
        fez_reg_write(s, REG_PRATE0 + c->which, c->value);
        break;
      case CHANGE_ROUTE: if (!c->remove) fez_set_route(s, SRC_TABLE[c->which].addr, c->dst, c->value, &fault); break;
      case CHANGE_LEVEL: s->master_level = c->value; break;
      case CHANGE_BLOCK: vm_set_block(&s->vm, c->which, ch->src[c->which]); break;
    }
  }
}

int changes_block(const Changes *ch, int block) {
  for (int i = 0; i < ch->n; i++) if (ch->c[i].kind == CHANGE_BLOCK && ch->c[i].which == block) return 1;
  return 0;
}

/* ---------------------------------------------------------------- taking them back */

static const char *reg_name(int addr) {
  for (int i = 0; i < NAME_COUNT; i++) if (NAME_TABLE[i].addr == addr) return NAME_TABLE[i].name;
  return "?";
}

static int only_happens(int addr) { RegEntry e; return find_reg(reg_name(addr), &e) && e.wo; }

/* Add to a text that never overruns: *n goes past cap when it is full. */
static void put(char *out, int cap, int *n, const char *fmt, ...) {
  if (*n >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  *n += vsnprintf(out + *n, (size_t)(cap - *n), fmt, ap);
  va_end(ap);
}

int changes_undo(const Changes *ch, FezSynth *s, char *out, int cap) {
  int n = 0;
  out[0] = '\0';
  for (int i = 0; i < ch->n; i++) {
    const Change *c = &ch->c[i];
    int at;
    switch (c->kind) {
      case CHANGE_REG: if (!only_happens(c->which)) put(out, cap, &n, "reg %s %d\n", reg_name(c->which), fez_reg_read(s, c->which)); break;
      case CHANGE_PULSER: put(out, cap, &n, "pulser %d on %d rate %d\n", c->which, s->pulsers[c->which].on ? 1 : 0, fez_reg_read(s, REG_PRATE0 + c->which)); break;
      case CHANGE_LEVEL: put(out, cap, &n, "level %d\n", s->master_level); break;
      case CHANGE_ROUTE:
        at = find_route(s, c->which, c->dst);
        if (at >= 0) put(out, cap, &n, "route %s %s %d\n", SRC_TABLE[c->which].name, reg_name(c->dst), s->routes[at].w);
        else if (!c->remove) put(out, cap, &n, "remove route %s %s\n", SRC_TABLE[c->which].name, reg_name(c->dst));
        break;
      case CHANGE_BLOCK: {
        const char *src = s->vm.blocks[c->which].src;
        if (!src[0]) { put(out, cap, &n, "remove block %d\n", c->which); break; }
        put(out, cap, &n, "block %d\n", c->which);
        for (;;) {
          int len = (int)strcspn(src, "\n");
          put(out, cap, &n, "> %.*s\n", len, src);
          if (!src[len]) break;
          src += len + 1;
        }
      }
    }
  }
  return n < cap;
}

/* ---------------------------------------------------------------- in words */

void changes_words(const Changes *ch, int i, char *out, int cap) {
  const Change *c = &ch->c[i];
  size_t n = (size_t)cap;
  switch (c->kind) {
    case CHANGE_REG:
      if (c->which >= REG_BP0 && c->which <= REG_BP15) {           /* a mask of pulsers: which run the block */
        int k = snprintf(out, n, "B%X RUN BY", c->which - REG_BP0);
        for (int p = 0; p < NUM_PULSERS; p++) if (c->value >> p & 1) put(out, cap, &k, " P%d", p);
        if (!(c->value & ((1 << NUM_PULSERS) - 1))) put(out, cap, &k, " NO PULSER");
      } else if (only_happens(c->which)) snprintf(out, n, "%s %d", reg_name(c->which), c->value);
      else snprintf(out, n, "%s %d > %d", reg_name(c->which), c->was, c->value);
      break;
    case CHANGE_PULSER:
      if (!c->on) snprintf(out, n, "P%d OFF", c->which);
      else if (!c->was_on) snprintf(out, n, "P%d ON AT %d", c->which, c->value);
      else snprintf(out, n, "P%d RATE %d > %d", c->which, c->was, c->value);
      break;
    case CHANGE_ROUTE:
      if (c->remove) snprintf(out, n, "NO ROUTE %s TO %s", SRC_TABLE[c->which].name, reg_name(c->dst));
      else if (c->had) snprintf(out, n, "%s TO %s %d > %d", SRC_TABLE[c->which].name, reg_name(c->dst), c->was, c->value);
      else snprintf(out, n, "ROUTE %s TO %s %d", SRC_TABLE[c->which].name, reg_name(c->dst), c->value);
      break;
    case CHANGE_LEVEL: snprintf(out, n, "LEVEL %d > %d", c->was, c->value); break;
    case CHANGE_BLOCK: snprintf(out, n, c->remove ? "B%X EMPTIED" : "B%X", c->which); break;
  }
}
