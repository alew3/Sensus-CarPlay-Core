/* two.c - see two.h. The rules are those of fingers() in carplay.c: a tap is the iPhone's only if the page was told of it, as it may be meant for something of the
 * unit's over the picture; a swipe that begins on the picture is, also without that, and one that comes in from outside is not. Two fingers on the picture at once are,
 * from where each came down. */
#include "two.h"

enum { UP, WAITS, LIFTED, GOES, LEAVES, STAYS };       /* WAITS: nobody has said yet that it is for the iPhone; LIFTED: and it has gone up again; LEAVES: one that went has gone up in this look;
                                                        * STAYS: the other one of two has gone up, and it is not known whether this one is to go on by itself */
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

static int down(const two_hand *s) { return s->is[1] && s->is[7]; }      /* both of the iPhone's */
static int lift(two_hand *s, u8 (*out)[TWO_REPORT], int k)      /* both go up, where they are */
{
  k = say(s, out, k);
  s->is[1] = s->is[7] = 0; s->lift_at = 0;
  return say(s, out, k);
}

/* It is for the iPhone: from where it came down to where it is now. At most four reports */
static int pass(two_hand *s, two_finger *f, u32 time, u8 (*out)[TWO_REPORT], int k)
{
  if (s->lift_at) k = lift(s, out, k);
  int slot = !s->is[1] ? 0 : !s->is[7] ? 1 : -1;
  if (slot < 0) return k;                              /* a third one: when another has gone up */
  put(s, slot, 1, f->from_x, f->from_y); k = say(s, out, k);
  put(s, slot, 1, f->x, f->y); k = say(s, out, k);
  s->late = 0; s->fast_at = 0; s->pasts = 0; s->still_at = time;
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
 * The car's screen finds fingers by rays of light, along and across. Two of them are two columns and two rows for it, and which row belongs to which column it has to find out: do the two
 * lean like "/" or like "\"? How far they are apart is right in both cases. By the log of a car (53 times two fingers, 9400 looks) it knows
 *  - if one was there before the other, and they came down clear of each other in both directions,
 *  - and while they are turned past the point where one is above the other: 47 times in less than PASSES_MS, all of them right.
 * It guesses if they come down in the same moment, or above each other, and after they were above each other for longer, or near each other too. Every other time that is wrong. Mostly it finds
 * that out by itself, in the first 0.3 seconds after they have parted, and then the two change sides from one look to the next: a map leaps by 35 to 99 degrees. In 10 of 12 cases it changed
 * its mind to "/", and the other two it took back: so does a right hand lean. `side` learns that from all that is known, as a left hand leans like "\".
 *
 * So what the iPhone is told begins where the fingers are, and is turned from then on by as much as they are. Where the screen can only guess, and what it says is not how this hand leans, they
 * are not turned until it has had the time to change its mind: a turn that comes late is better than one the wrong way. If it does, or it was right, it goes on from there: a map never leaps.
 * While one is above the other and they are near each other too, as before a map is zoomed, their shadows are one, and the direction is not known at all: they are not turned either (nearer
 * than NEAR they never came out leaning the other way in less than PASSES_MS). */
enum { ONE = 1 << 14, CLOSE = 48, NEAR = 200, WIDE = 200, KNOWN_MS = 8, PASSES_MS = 400, DOUBT_MS = 350, GAP_MS = 100, SAME = 40, JUMP = 24, LEFT = -3 };      /* dots, and ms */
static int size_of(int v) { return v < 0 ? -v : v; }
static int more_of(int a, int b) { return a > b ? a : b; }
static int less_of(int a, int b) { return a < b ? a : b; }
static u32 root(u32 v)
{
  u32 r = 0, bit = 1u << 30;
  while (bit > v) bit >>= 2;
  for (; bit; bit >>= 2) if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
  return r;
}
static int length16(two_spot v) { return (int)root((u32)(v.x * v.x + v.y * v.y) << 8); }      /* in 1/16 dots: x and y are below 2048 */
static two_spot arrow(two_spot v, two_spot none)       /* of length ONE, the same way. none: if it has no way */
{
  int l = length16(v);
  if (!l) return none;
  return (two_spot){ v.x * (ONE * 16) / l, v.y * (ONE * 16) / l };
}
static int part_of(int v, int of) { return (v < 0 ? v - of / 2 : v + of / 2) / of; }
static two_spot turned(two_spot a, two_spot b, int back)      /* a turned by as much as b points away from the x axis, or back by that */
{
  int y = back ? -b.y : b.y;
  return (two_spot){ part_of(a.x * b.x - a.y * y, ONE), part_of(a.x * y + a.y * b.x, ONE) };
}
static two_spot whole_one(two_spot a)                  /* of length ONE again: what is multiplied often grows or shrinks a little each time */
{
  int l = (int)root((u32)(a.x * a.x + a.y * a.y));
  return l ? (two_spot){ a.x * ONE / l, a.y * ONE / l } : (two_spot){ ONE, 0 };
}
static void learn(two_hand *s, int lean) { s->keep.side -= lean; if (s->keep.side > 3) s->keep.side = 3; else if (s->keep.side < 2 * LEFT) s->keep.side = 2 * LEFT; }

int two_likely(const two_hand *s) { return s->keep.side > LEFT ? -1 : 1; }

static two_spot leans(two_hand *s, two_spot v, u32 time, int first)      /* v: from the first to the second, as the screen says. Gives the same for the iPhone's two */
{
  two_pair *p = &s->pair;
  int x = size_of(v.x), y = size_of(v.y), l = length16(v), likely = two_likely(s), says = (v.x < 0) == (v.y < 0) ? 1 : -1, close = x < CLOSE || y < CLOSE, near = close && l < NEAR * 16, lean, leaps = 0;
  if (first) {
    int known = !close && s->alone >= KNOWN_MS, again = p->ended && (int)(time - p->ended) < GAP_MS && apart(x, size_of(p->d.x)) < SAME && apart(y, size_of(p->d.y)) < SAME;
    if (known) { p->lean = says; p->open = 0; learn(s, says); }
    else if (!again) p->open = 1;                      /* again: it had lost both for a moment, and they are as they were */
    p->since = time; p->d = v;
  }
  else if (close || p->close) {                        /* also as they part: what it says then is new */
    if (close != p->close) { p->since = time; if (p->open) p->open = 1; }
    if (!p->open && says != p->says) { p->lean = -p->lean; leaps = less_of(x, y) + less_of(size_of(p->d.x), size_of(p->d.y)) > JUMP; }      /* on the way past each other, if it is not far from the one side to the other */
    if (near || (close && (int)(time - p->since) > PASSES_MS)) p->open = 1;
  }
  else if (says != p->says) { p->open = says == likely ? 1 : 2; p->since = time; s->keep.flips++; learn(s, says); }      /* it has changed its mind. 2: to what it took back each time: that does not count */
  lean = p->lean;
  if (p->open) {
    p->lean = likely;
    if (!close && (says == likely || (p->open == 1 && ((x >= WIDE && y >= WIDE) || (int)(time - p->since) > DOUBT_MS)))) { p->lean = says; p->open = 0; }
  }

  two_spot d = { x, p->lean * y };
  if (d.x * p->d.x + d.y * p->d.y < 0) { d.x = -d.x; d.y = -d.y; }      /* the screen may also give each the number of the other */
  if (first) p->told = arrow(v, (two_spot){ ONE, 0 });
  two_spot way = arrow(d, p->told);
  int stiff = !l || (p->open && (near || says != likely));
  if (first || (!stiff && (leaps || p->lean != lean || p->stiff))) p->turn = whole_one(turned(p->told, way, 1));
  if (!stiff) p->told = turned(p->turn, way, 0);
  p->d = d; p->says = says; p->close = close; p->stiff = stiff;
  if (!stiff && p->turn.x == ONE && !p->turn.y) return d;      /* not turned against the fingers: exactly where they are */
  return (two_spot){ part_of(p->told.x * (l / 16) + p->told.x * (l % 16) / 16, ONE), part_of(p->told.y * (l / 16) + p->told.y * (l % 16) / 16, ONE) };
}

/* ---- when they are slow, and when they go up ----
 * A finger that comes off the glass seems to move, as its shadow changes: in a car mostly 6 dots in the last 20 to 45 ms, up to 29. The iPhone takes that for a push, and a map glides on that
 * was to stay where it was. So what is slow is told a little later, LATE_MS at most: that is no more than SLOW dots behind, and if they go up in that time it is never told. As soon as they are
 * faster for longer than that takes, the iPhone catches up.
 * Two go up on the iPhone at once, as the first of them does on the glass, and the other one counts again only when it goes on by itself. If they were not fast, they are held for a moment
 * before that, for the iPhone takes the speed of the last moves. If they were, that is what it is for. */
enum { LATE_MS = 45, SLOW = 3, KEPT_MS = 40, FAR_OFF = 32, STOPPED_MS = 100, SHADE_MS = 30, FAST_MS = 100, FAST = 300, ALONE_MS = 150 };      /* FAST: dots a second */
static int off_by(two_spot a, two_spot b) { return more_of(apart(a.x, b.x), apart(a.y, b.y)); }
static two_spot before(const two_hand *s, int slot, u32 when)      /* where it should have been then; between two looks: in between */
{
  two_spot b = s->aim[slot];
  u32 later = when;
  for (u32 i = 0; i < s->pasts && i < TWO_PAST; i++) {
    int k = (int)((s->pasts - 1 - i) % TWO_PAST), ms = (int)(s->past[k].time - when);
    two_spot a = s->past[k].at[slot];
    if (ms <= 0) { int all = (int)(later - s->past[k].time); return all > 0 && i ? (two_spot){ a.x - (b.x - a.x) * ms / all, a.y - (b.y - a.y) * ms / all } : a; }
    b = a; later = s->past[k].time;
  }
  return b;
}
static void follow(two_hand *s, u32 time)              /* those of the iPhone's that are down go after `aim` */
{
  int since = s->pasts ? (int)(time - s->past[(s->pasts - 1) % TWO_PAST].time) : 0, moved = 0, off = 0;
  s->past[s->pasts % TWO_PAST].time = time; s->past[s->pasts % TWO_PAST].at[0] = s->aim[0]; s->past[s->pasts++ % TWO_PAST].at[1] = s->aim[1];
  for (int i = 0; i < 2; i++) if (s->is[6 * i + 1]) {
    const u8 *r = s->is + 6 * i;
    moved = more_of(moved, off_by(s->aim[i], before(s, i, time - LATE_MS)));
    off = more_of(off, off_by(s->aim[i], (two_spot){ r[2] | r[3] << 8, r[4] | r[5] << 8 }));
  }
  if (moved <= SLOW) { s->fast_at = 0; s->late += since; if (s->late > LATE_MS) s->late = LATE_MS; }
  else {
    if (!s->fast_at) s->fast_at = time | !time;
    if (off >= FAR_OFF || (int)(time - s->fast_at) >= KEPT_MS) s->late = more_of(s->late - since, 0);
  }
  for (int i = 0; i < 2; i++) if (s->is[6 * i + 1]) {
    two_spot a = before(s, i, time - (u32)s->late);
    const u8 *r = s->is + 6 * i;
    if (a.x == (r[2] | r[3] << 8) && a.y == (r[4] | r[5] << 8)) continue;
    put(s, i, 1, a.x, a.y); s->still_at = time;
  }
}
static int fast(const two_hand *s, u32 time)           /* before they began to come off the glass */
{
  int far = 0, ms = s->pasts ? (int)(time - SHADE_MS - s->past[s->pasts > TWO_PAST ? s->pasts % TWO_PAST : 0].time) : 0;
  if (ms > FAST_MS) ms = FAST_MS;
  if (ms < FAST_MS / 3) return 0;
  for (int i = 0; i < 2; i++) far = more_of(far, off_by(before(s, i, time - SHADE_MS), before(s, i, time - SHADE_MS - (u32)ms)));
  return far * 1000 / ms >= FAST;
}
static int part(two_hand *s, u32 time, u8 (*out)[TWO_REPORT], int k)      /* they are not both down any more */
{
  int moving = fast(s, time), left = 0, off = 0;
  s->both = 0; s->pair.ended = time | !time; s->parted = time;
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    if (f->state == LEAVES) f->state = UP;
    else if (f->state == GOES) { f->state = STAYS; f->from_x = f->x; f->from_y = f->y; left = 1; }
  }
  for (int i = 0; i < 2; i++) { const u8 *r = s->is + 6 * i; off = more_of(off, off_by(s->aim[i], (two_spot){ r[2] | r[3] << 8, r[4] | r[5] << 8 })); }
  s->end.news = left ? 1 : 3; s->end.fast = moving; s->end.off = off; s->end.after = s->end.further = 0;
  s->lift_at = moving ? time : s->still_at + STOPPED_MS;
  s->lift_at |= !s->lift_at;
  return (int)(time - s->lift_at) >= 0 ? lift(s, out, k) : k;
}
static void inside(two_hand *s)                        /* what is turned against the fingers may be beside the picture: both are moved then, so that they stay as they are to each other */
{
  two_spot *a = s->aim;
  int left = less_of(a[0].x, a[1].x), right = more_of(a[0].x, a[1].x), top = less_of(a[0].y, a[1].y), low = more_of(a[0].y, a[1].y);
  int x = left < 0 ? -left : right > s->w ? s->w - right : 0, y = top < 0 ? -top : low > s->h ? s->h - low : 0;
  for (int i = 0; i < 2; i++) { a[i].x = scaled(a[i].x + x, s->w, s->w); a[i].y = scaled(a[i].y + y, s->h, s->h); }
}

/* All that the screen has said of one moment has been taken in: what the iPhone is told of it */
static int settle(two_hand *s, u32 time, u8 (*out)[TWO_REPORT], int k)
{
  two_finger *g[2] = { 0 }, *a = 0, *b = 0;
  int leaves = 0;
  if (s->lift_at && (int)(time - s->lift_at) >= 0) k = lift(s, out, k);
  for (int j = 0; j < TWO_HANDS; j++) leaves |= s->f[j].state == LEAVES;
  if (leaves && down(s)) k = part(s, time, out, k);
  else if (leaves) for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    if (f->state != LEAVES) continue;
    k = say(s, out, k); s->is[6 * f->slot + 1] = 0; f->state = UP; k = say(s, out, k);      /* the last move first; where it was last: the corner is no place of its own */
  }
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    int far = apart(f->x, f->from_x) + apart(f->y, f->from_y) > SWIPE;
    if (f->state == WAITS && !f->came_in && far) k = pass(s, f, time, out, k);
    else if (f->state == STAYS && far && (int)(time - s->parted) >= ALONE_MS) { s->end.news |= 4; s->end.after = (int)(time - s->parted); f->from_x = f->x; f->from_y = f->y; k = pass(s, f, time, out, k); }
  }
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    if (f->state != GOES && f->state != STAYS && (f->state != WAITS || f->came_in)) continue;
    if (!a) a = f; else if (!b) b = f;
  }
  if (b && (int)(b->began - a->began) < 0) { two_finger *c = a; a = b; b = c; }      /* the one that came first */
  if (b) for (int i = 0; i < 2; i++) {
    two_finger *f = i ? b : a;
    if (f->state == STAYS) { f->from_x = f->x; f->from_y = f->y; }
    if (f->state != GOES) k = pass(s, f, time, out, k);
  }

  for (int j = 0; j < TWO_HANDS; j++) if (s->f[j].state == GOES) g[s->f[j].slot] = &s->f[j];
  if (!g[0] || !g[1]) {
    for (int i = 0; i < 2; i++) if (g[i]) { s->aim[i] = (two_spot){ g[i]->x, g[i]->y }; follow(s, time); }
    return k;
  }
  int first = !s->both;
  if (first) { s->both = 1; s->alone = apart((int)(g[0]->began - g[1]->began), 0); s->looks = 0; s->look_at = time; }
  else if (g[0]->seen != time && g[1]->seen != time) return k;
  two_spot v = { g[1]->x - g[0]->x, g[1]->y - g[0]->y }, to = leans(s, v, time, first);
  if (s->keep.plain) to = v;
  s->aim[0] = (two_spot){ (g[0]->x + g[1]->x - to.x) >> 1, (g[0]->y + g[1]->y - to.y) >> 1 };
  s->aim[1] = (two_spot){ s->aim[0].x + to.x, s->aim[0].y + to.y };
  inside(s);
  if (s->looks < TWO_LOOKS) {
    two_look *l = &s->look[s->looks++];
    u32 ms = time - s->look_at;
    l->x = (short)v.x; l->y = (short)v.y; l->ms = (u8)(ms > 255 ? 255 : ms); l->other = (u8)((s->pair.lean != s->pair.says) | s->pair.stiff << 1);
    s->look_at = time;
  }
  follow(s, time);
  return k;
}

static void heard(two_hand *s, const touch *e, u32 time, u32 now, const int *area, int w, int h)      /* one touch of the list */
{
  two_finger *f = of(s, e->finger);
  if (!f || (f->seen && (int)(time - f->seen) <= 0)) return;      /* the list was changing just then, and gave one twice */
  f->seen = time | !time;
  if (f->state != GOES && f->state != STAYS && (int)(now - time) > OLD_MS) return;      /* but one that goes has to go up, however late that is heard of */
  if (!e->down) {
    f->outside = (int)e->x == area[0] && (int)e->y == area[1] ? time | !time : 0;
    if (f->state == STAYS) { s->end.news |= 2; s->end.after = (int)(time - s->parted); s->end.further = more_of(apart(f->x, f->from_x), apart(f->y, f->from_y)); f->state = UP; }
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
  s->w = w; s->h = h;
  for (i = n - added(s, t, n); i < n && k + 20 <= TWO_MOST; i++) {      /* one moment gives ten at most, and what comes below as many. What does not fit is taken at the next look */
    u32 time = whole(t[i].time, now);
    heard(s, t + i, time, now, area, w, h);
    while (i + 1 < n && t[i + 1].time == t[i].time) heard(s, t + ++i, time, now, area, w, h);      /* the screen sees all fingers at once, and DiPO.exe keeps them so */
    k = settle(s, time, out, k);
  }
  memcpy(s->had, t, (size_t)i * sizeof *t);
  s->n = i;

  if (s->lift_at && (int)(now - s->lift_at) >= 0) k = lift(s, out, k);
  two_finger *newest = 0;
  int goes = 0;
  if (pressed) { s->press = 1; s->press_at = now; }
  else if ((int)(now - s->press_at) > WORD_MS) s->press = 0;      /* DiPO.exe does not have it */
  for (int j = 0; j < TWO_HANDS; j++) {
    two_finger *f = &s->f[j];
    int young = (int)(now - f->began) <= OLD_MS;
    if (f->state == LIFTED && !young) f->state = UP;
    if (f->state == GOES && (int)(now - f->seen) > LOST_MS) {      /* nobody has said that it went up */
      f->state = UP;
      if (down(s)) k = lift(s, out, part(s, now, out, k)); else { k = say(s, out, k); s->is[6 * f->slot + 1] = 0; }
    }
    if (f->state == STAYS && (int)(now - f->seen) > LOST_MS) f->state = UP;
    if ((f->state == GOES || f->state == STAYS) && young) goes = 1;
    if ((f->state == WAITS || f->state == LIFTED) && young && (!newest || (int)(f->began - newest->began) > 0)) newest = f;
  }
  if (s->press && newest) { k = pass(s, newest, now, out, k); s->press = 0; }
  else if (goes) s->press = 0;                         /* it was one that goes already */
  return say(s, out, k);
}
