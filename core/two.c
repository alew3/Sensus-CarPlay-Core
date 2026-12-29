/* two.c - see two.h. The rules are those of fingers() in carplay.c: a tap is the iPhone's only if the page was told of it, as it may be meant for something of the
 * unit's over the picture; a swipe that begins on the picture is, also without that, and one that comes in from outside is not. Two fingers on the picture at once are,
 * from where each came down. */
#include "two.h"

enum { UP, WAITS, LIFTED, GOES };                      /* WAITS: nobody has said yet that it is for the iPhone; LIFTED: and it has gone up again */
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

void two_begin(two_hand *s) { memset(s, 0, sizeof *s); s->n = -1; s->is[6] = s->said[6] = 1; }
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

int two_take(two_hand *s, const touch *t, int n, u32 now, int pressed, const int *area, int w, int h, u8 (*out)[TWO_REPORT])
{
  int k = 0, i;
  if (n > TWO_LIST) n = TWO_LIST;
  for (i = n - added(s, t, n); i < n && k + 12 <= TWO_MOST; i++) {      /* what does not fit is taken at the next look */
    const touch *e = t + i;
    u32 time = whole(e->time, now);
    two_finger *f = of(s, e->finger), *a = 0, *b = 0;
    if (!f || (f->seen && (int)(time - f->seen) <= 0)) continue;      /* the list was changing just then, and gave one twice */
    f->seen = time | !time;
    if (f->state != GOES && (int)(now - time) > OLD_MS) continue;      /* but one that goes has to go up, however late that is heard of */
    if (e->down) {
      int x = scaled((int)e->x - area[0], area[2], w), y = scaled((int)e->y - area[1], area[3], h);
      if (f->state == UP || f->state == LIFTED) {
        f->state = WAITS; f->began = time; f->from_x = x; f->from_y = y;
        f->came_in = f->outside && time - f->outside < OUTSIDE_MS;
      } else if (f->state == GOES) put(s, f->slot, 1, x, y);
      f->x = x; f->y = y;
    } else {
      f->outside = (int)e->x == area[0] && (int)e->y == area[1] ? time | !time : 0;
      if (f->state == WAITS) f->state = LIFTED;
      else if (f->state == GOES) {
        k = say(s, out, k);                            /* its last move first */
        put(s, f->slot, 0, f->x, f->y); k = say(s, out, k);      /* where it was last: the corner is no place of its own */
        f->state = UP;
      }
    }
    if (f->state == WAITS && !f->came_in && apart(f->x, f->from_x) + apart(f->y, f->from_y) > SWIPE) k = pass(s, f, out, k);
    for (int j = 0; j < TWO_HANDS; j++) {
      two_finger *g = &s->f[j];
      if (g->state != GOES && (g->state != WAITS || g->came_in)) continue;
      if (!a) a = g; else if (!b) b = g;
    }
    if (b && (int)(b->began - a->began) < 0) { two_finger *c = a; a = b; b = c; }      /* the one that came first */
    if (b && a->state == WAITS) k = pass(s, a, out, k);
    if (b && b->state == WAITS) k = pass(s, b, out, k);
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
    if (f->state == GOES && (int)(now - f->seen) > LOST_MS) { put(s, f->slot, 0, f->x, f->y); f->state = UP; }      /* nobody has said that it went up */
    if (f->state == GOES && young) goes = 1;
    if ((f->state == WAITS || f->state == LIFTED) && young && (!newest || (int)(f->began - newest->began) > 0)) newest = f;
  }
  if (s->press && newest) { k = pass(s, newest, out, k); s->press = 0; }
  else if (goes) s->press = 0;                         /* it was one that goes already */
  return say(s, out, k);
}
