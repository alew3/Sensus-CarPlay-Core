/* two.c - see two.h. The rules are those of fingers() in carplay.c: a tap is the iPhone's only if the page was told of it, as it may be meant for something of the
 * unit's over the picture; a swipe that begins on the picture is, also without that, and one that comes in from outside is not. Two fingers on the picture at once are,
 * from where each came down. */
#include "two.h"

enum { UP, WAITS, LIFTED, GOES, LEAVES };              /* WAITS: nobody has said yet that it is for the iPhone; LIFTED: and it has gone up again; LEAVES: one that went has gone up in this look */
enum { OLD_MS = 1500, WORD_MS = 400, SWIPE = 24, OUTSIDE_MS = 60, LOST_MS = 30000 };

int two_describe(u8 *d, int w, int h)
{
  static const u8 finger[] = {
    0x05, 0x0D, 0x09, 0x22, 0xA1, 0x02,                /* a finger: what follows belongs together */
    0x05, 0x0D, 0x15, 0x00, 0x25, 0x01, 0x09, 0x38, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,      /* which of the two: 0 or 1, 8 bits */
    0x09, 0x33, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02, 0x75, 0x07, 0x95, 0x01, 0x81, 0x01,      /* it touches: 1 bit, and 7 without a meaning */
    0x05, 0x01, 0x09, 0x30, 0x15, 0x00, 0x26, 0x00, 0x00, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02,      /* x, from 0 to w, 16 bits */
    0x09, 0x31, 0x15, 0x00, 0x26, 0x00, 0x00, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02,      /* y */
    0xC0 };
  enum { X_AT = 41, Y_AT = 54 };
  static const u8 screen[] = { 0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01 };
  int n = sizeof screen;
  memcpy(d, screen, sizeof screen);
  for (int i = 0; i < 2; i++, n += (int)sizeof finger) {
    memcpy(d + n, finger, sizeof finger);
    d[n + X_AT] = (u8)w; d[n + X_AT + 1] = (u8)(w >> 8); d[n + Y_AT] = (u8)h; d[n + Y_AT + 1] = (u8)(h >> 8);
  }
  d[n++] = 0xC0;
  return n;
}

static u32 whole(u32 time, u32 now) { now += 1000; return now - (u16)(now - time); }      /* as in carplay.c */
static int apart(int a, int b) { return a > b ? a - b : b - a; }
static int scaled(int v, int size, int to) { v = v * to / (size > 0 ? size : 1); return v < 0 ? 0 : v > to ? to : v; }

static void put(two_hand *s, int slot, int down, int x, int y)
{
  u8 *r = s->is + 6 * slot;
  r[0] = (u8)slot; r[1] = (u8)down; r[2] = (u8)x; r[3] = (u8)(x >> 8); r[4] = (u8)y; r[5] = (u8)(y >> 8);
}
static int say(two_hand *s, u8 (*out)[TWO_REPORT], int k)      /* only what is news */
{
  if (!memcmp(s->said, s->is, TWO_REPORT)) return k;
  memcpy(out[k], s->is, TWO_REPORT); memcpy(s->said, s->is, TWO_REPORT);
  return k + 1;
}

void two_begin(two_hand *s) { memset(s, 0, offsetof(two_hand, keep)); s->n = -1; s->is[6] = s->said[6] = 1; }
int two_lift(two_hand *s, u8 *out)
{
  int was = s->is[1] | s->is[7];
  s->is[1] = s->is[7] = 0;
  memcpy(out, s->is, TWO_REPORT);
  two_begin(s);
  return was;
}

/* It is for the iPhone: from where it came down to where it is now. At most three reports */
static int pass(two_hand *s, two_finger *f, u8 (*out)[TWO_REPORT], int k)
{
  int slot = !s->is[1] ? 0 : !s->is[7] ? 1 : -1;
  if (slot < 0) return k;                              /* a third one: when another has gone up */
  put(s, slot, 1, f->from_x, f->from_y); k = say(s, out, k);
  put(s, slot, 1, f->x, f->y); k = say(s, out, k);
  if (f->state == LIFTED) { put(s, slot, 0, f->x, f->y); k = say(s, out, k); f->state = UP; }
  else { f->slot = slot; f->state = GOES; }
  return k;
}

/* What is new at the list's end. The list keeps its last 60 touches for as long as no other comes, and their times begin anew every 65.5 seconds: by the time
 * alone an old one would look like a new one */
static int added(const two_hand *s, const touch *t, int n)
{
  if (s->n < 0) return 0;
  for (int a = 0; a < n; a++) if (n - a <= s->n && !memcmp(t, s->had + s->n - (n - a), (size_t)(n - a) * sizeof *t)) return a;
  return n;
}

static two_finger *of(two_hand *s, u32 finger)         /* its place, or the one of a finger that has been up for longest. 0: five are down */
{
  two_finger *oldest = 0;
  for (int i = 0; i < TWO_HANDS; i++) if (s->f[i].finger == finger && s->f[i].seen) return &s->f[i];
  for (int i = 0; i < TWO_HANDS; i++) if (s->f[i].state == UP && (!oldest || (int)(s->f[i].seen - oldest->seen) < 0)) oldest = &s->f[i];
  if (oldest) { memset(oldest, 0, sizeof *oldest); oldest->finger = finger; }
  return oldest;
}

/* ---- which of the two is where ----
 * The car's screen finds fingers by rays of light, along and across. Two of them are two columns and two rows for it, and which row belongs to which column it has to find out,
 * most likely by where they were just before. While both are at the same height that does not tell: it may then take two that went through for two that turned back, and a map
 * that is turned turns back with them. (That a map does so was seen in a car. That this is why is a guess, and the log is to tell.)
 * How far apart they are along each axis is right all the same, only not in which direction. So the screen's word counts, with one exception: if two come to the same height
 * and are apart again after about as long as it takes to go through it at that speed, they have gone through. Turning back takes longer, or they were slower before. A screen
 * that says so by itself again and again is right by itself, and is believed from then on. */
enum { NEAR = 16, SLOWEST = 120, LOOSE = 12, PART = 20, TOO_LONG = 600, SPAN = 55, JUMP = 80, SAME_LOOK = 5 };      /* dots, dots a second, percent, and ms */
static int size_of(int v) { return v < 0 ? -v : v; }
static int speed_of(const two_axis *a, int span)       /* over its last `span` ms: the straight line that fits best. In dots a second, 0: too little to say */
{
  int k = 0, t1 = 0, d1 = 0, tt = 0, td = 0;
  for (int i = a->n - 1; i >= 0 && a->when[a->n - 1] - a->when[i] <= (u32)span; i--, k++) {
    int ms = -(int)(a->when[a->n - 1] - a->when[i]);
    t1 += ms; d1 += a->past[i]; tt += ms * ms; td += ms * a->past[i];
  }
  int q = k * tt - t1 * t1;
  return k < 3 || q <= 0 ? 0 : (k * td - t1 * d1) * 500 / q * 2;      /* fits in 32 bits: the first part is at most 8 * 8 / 4 * 110 * 1712 */
}
static void follow(two_hand *s, two_axis *a, int r, u32 time)      /* r: from the first to the second along one axis, as the screen says */
{
  int size = size_of(r), near = size <= NEAR, d = a->other ? -r : r, l = a->n - 1;
  if (l >= 0) {
    int ms = (int)(time - a->when[l]), going = a->going && ms <= TOO_LONG, way = ms <= TOO_LONG ? size_of(a->speed) * ms / 1000 : 0, over = way - size_of(a->past[l]), side = a->past[l] < 0 ? -1 : 1;
    int through = going && over > 0;                   /* by now, at that speed: and `over` is how far beyond it */
    if (near) { if (going) d = through ? -side * size : side * size; }
    else if (through && size_of(size - over) <= LOOSE + way * PART / 100) {
      if ((r < 0) != (a->says < 0)) s->keep.through++;
      else { s->keep.back++; if (s->keep.back * 16 > s->keep.through) d = -side * size; }
    }
    else if (!a->near && size_of(r - a->said) > JUMP + way) { d = r; a->n = 0; }      /* it has changed its mind far from there: that is its word too */
  }
  a->is = d; a->said = r;
  if (near) { a->near = 1; return; }
  a->other = d != r;
  if (a->near) { a->near = 0; a->n = 0; }              /* how they came to it does not tell how they go on */
  if (a->n && time - a->when[a->n - 1] < SAME_LOOK) a->n--;
  if (a->n == TWO_PAST) { a->n--; memmove(a->past, a->past + 1, sizeof a->past - sizeof *a->past); memmove(a->when, a->when + 1, sizeof a->when - sizeof *a->when); }
  a->past[a->n] = d; a->when[a->n++] = time; a->says = r;
  a->speed = speed_of(a, SPAN);
  a->going = (a->speed < 0) != (d < 0) && size_of(a->speed) >= SLOWEST && size_of(a->speed) * 4 >= size_of(speed_of(a, 2 * SPAN)) * 3;      /* and not about to stop */
}

/* All that the screen has said of one moment has been taken in: what the iPhone is told of it */
static int settle(two_hand *s, u32 time, u8 (*out)[TWO_REPORT], int k)
{
  two_finger *g[2] = { 0 }, *a = 0, *b = 0;
  int leaves = 0;
  for (int j = 0; j < TWO_HANDS; j++) if (s->f[j].state >= GOES) { g[s->f[j].slot] = &s->f[j]; leaves |= s->f[j].state == LEAVES; }
  if (leaves) {
    int mixed = s->both && !s->keep.plain && (s->axis[0].other || s->axis[1].other);      /* then no finger of the screen is where the iPhone has one: the one that stays begins anew, from where it is then */
    k = say(s, out, k);                                /* the last move first */
    for (int i = 0; i < 2; i++) if (g[i] && (g[i]->state == LEAVES || mixed)) { s->is[6 * i + 1] = 0; g[i]->state = UP; }      /* where it was last: the corner is no place of its own */
    k = say(s, out, k);
    s->both = 0;                                       /* a third one may take the place at once: another pair */
  }
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    if (f->state == WAITS && !f->came_in && apart(f->x, f->from_x) + apart(f->y, f->from_y) > SWIPE) k = pass(s, f, out, k);
  }
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    if (f->state != GOES && (f->state != WAITS || f->came_in)) continue;
    if (!a) a = f; else if (!b) b = f;
  }
  if (b && (int)(b->began - a->began) < 0) { two_finger *c = a; a = b; b = c; }      /* the one that came first */
  if (b && a->state == WAITS) k = pass(s, a, out, k);
  if (b && b->state == WAITS) k = pass(s, b, out, k);

  g[0] = g[1] = 0;
  for (int j = 0; j < TWO_HANDS; j++) if (s->f[j].state == GOES) g[s->f[j].slot] = &s->f[j];
  if (!g[0] || !g[1]) {
    s->both = 0;
    for (int i = 0; i < 2; i++) if (g[i]) put(s, i, 1, g[i]->x, g[i]->y);
    return k;
  }
  int r[2] = { g[1]->x - g[0]->x, g[1]->y - g[0]->y };
  two_axis *x = &s->axis[0], *y = &s->axis[1];
  int anew = !s->both;
  if (anew) { memset(s->axis, 0, sizeof s->axis); s->looks = 0; s->look_at = time; s->alone = apart((int)(g[0]->began - g[1]->began), 0); s->both = 1; }
  else if (apart(r[0], x->said) + apart(r[1], y->said) > apart(r[0], -x->said) + apart(r[1], -y->said) + JUMP) {      /* it has given each the number of the other */
    x->other = !x->other; x->said = -x->said; x->says = -x->says; y->other = !y->other; y->said = -y->said; y->says = -y->says;
  }
  if (anew || g[0]->seen == time || g[1]->seen == time) {
    follow(s, x, r[0], time); follow(s, y, r[1], time);
    if (s->looks < TWO_LOOKS) {
      two_look *l = &s->look[s->looks++];
      u32 ms = time - s->look_at;
      l->x = (short)r[0]; l->y = (short)r[1]; l->ms = (u8)(ms > 255 ? 255 : ms); l->other = (u8)((x->is != r[0]) | (y->is != r[1]) << 1);
      s->look_at = time;
    }
  }
  int ox = x->is != r[0] && !s->keep.plain, oy = y->is != r[1] && !s->keep.plain;
  for (int i = 0; i < 2; i++) put(s, i, 1, g[i ^ ox]->x, g[i ^ oy]->y);
  return k;
}

static void heard(two_hand *s, const touch *e, u32 time, u32 now, const int *area, int w, int h)      /* one touch of the list */
{
  two_finger *f = of(s, e->finger);
  if (!f || (f->seen && (int)(time - f->seen) <= 0)) return;      /* the list was changing just then, and gave one twice */
  f->seen = time | !time;
  if (f->state != GOES && (int)(now - time) > OLD_MS) return;      /* but one that goes has to go up, however late that is heard of */
  if (!e->down) {
    f->outside = (int)e->x == area[0] && (int)e->y == area[1] ? time | !time : 0;
    f->state = f->state == WAITS ? LIFTED : f->state == GOES ? LEAVES : f->state;
    return;
  }
  f->x = scaled((int)e->x - area[0], area[2], w); f->y = scaled((int)e->y - area[1], area[3], h);
  if (f->state != UP && f->state != LIFTED) return;
  f->state = WAITS; f->began = time; f->from_x = f->x; f->from_y = f->y;
  f->came_in = f->outside && time - f->outside < OUTSIDE_MS;
}

int two_take(two_hand *s, const touch *t, int n, u32 now, int pressed, const int *area, int w, int h, u8 (*out)[TWO_REPORT])
{
  int k = 0, i;
  if (n > TWO_LIST) n = TWO_LIST;
  for (i = n - added(s, t, n); i < n && k + 14 <= TWO_MOST; i++) {      /* one moment gives six at most, and what comes below seven. What does not fit is taken at the next look */
    u32 time = whole(t[i].time, now);
    heard(s, t + i, time, now, area, w, h);
    while (i + 1 < n && t[i + 1].time == t[i].time) heard(s, t + ++i, time, now, area, w, h);      /* the screen sees all fingers at once, and DiPO.exe keeps them so */
    k = settle(s, time, out, k);
  }
  memcpy(s->had, t, (size_t)i * sizeof *t);
  s->n = i;

  two_finger *newest = 0;
  int goes = 0;
  if (pressed) { s->press = 1; s->press_at = now; }
  else if ((int)(now - s->press_at) > WORD_MS) s->press = 0;      /* DiPO.exe does not have it */
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    int young = (int)(now - f->began) <= OLD_MS;
    if (f->state == LIFTED && !young) f->state = UP;
    if (f->state == GOES && (int)(now - f->seen) > LOST_MS) { k = say(s, out, k); s->is[6 * f->slot + 1] = 0; f->state = UP; s->both = 0; }      /* nobody has said that it went up */
    if (f->state == GOES && young) goes = 1;
    if ((f->state == WAITS || f->state == LIFTED) && young && (!newest || (int)(f->began - newest->began) > 0)) newest = f;
  }
  if (s->press && newest) { k = pass(s, newest, out, k); s->press = 0; }
  else if (goes) s->press = 0;                         /* it was one that goes already */
  return say(s, out, k);
}
