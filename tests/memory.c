/* memory.c - what of the core needs no Windows, for test_memory.py to run under Valgrind: FFmpeg's decoder with h264/decoder.c, the parsers, the log's text
 * and the colours. They are used as core/video.c and core/log.c use them, and each block ends where what is in it ends.
 *
 *   memory play FILE               every picture; closed, and opened anew without
 *   memory broken FILE from count  with damage of all kinds, each time another; closed after four broken pictures, as video.c does
 *   memory nomem FILE from count   the request for memory with that number gets none
 *   memory small FILE              the parsers, the text and the colours
 *   memory fingers FILE            two fingers: what comes of touches, by the rules and at random
 *   memory turns FILE              two fingers that go past each other, with screens that see it, and some that do not
 *   memory leak FILE, late FILE    a block that is left, a read behind one: Valgrind has to find them, or it finds nothing else either */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "h264.h"
#include "h264/decoder.h"
#include "internal.h"
#include "two.h"

/* what is h264/back.S on the unit; soft_mark is setjmp here */
__attribute__((noreturn)) void soft_back(unsigned *mark) { longjmp((struct __jmp_buf_tag *)(void *)mark, 1); }

/* The decoder goes on from an address of ours to the next multiple of 64. One behind such a multiple, that costs it all that it has asked for to spare: so
 * its block ends a byte before ours, and Valgrind sees what is read behind it. */
enum { FRONT = 65 };
static long blocks, bytes, asked, none_at;
void *av_malloc(size_t n);                              /* the decoder's own */
void *ihu_alloc(size_t n)
{
  void *base;
  if (++asked == none_at || posix_memalign(&base, 64, n + FRONT)) return 0;
  memcpy(base, &n, sizeof n); blocks++; bytes += (long)n;
  return memset((u8 *)base + FRONT, 0, n);
}
void ihu_free(void *p)
{
  size_t n;
  if (!p) return;
  memcpy(&n, (u8 *)p - FRONT, sizeof n); blocks--; bytes -= (long)n;
  free((u8 *)p - FRONT);
}
static void closed(const char *when)
{
  soft_close();
  if (blocks || bytes) { printf("%s: %ld blocks are left, %ld bytes\n", when, blocks, bytes); exit(3); }
}

static u32 seed = 1;
static u32 any(u32 below) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return below ? seed % below : 0; }
static u8 *copy(const u8 *p, u32 n, u32 more) { u8 *b = malloc(n + more + !(n + more)); memcpy(b, p, n); memset(b + n, 0, more); return b; }

/* the file, and where each picture begins, with the settings that are in front of it */
static u8 *file;
static u32 at[4000], pictures;
static void load(const char *name)
{
  FILE *f = fopen(name, "rb");
  if (!f || fseek(f, 0, SEEK_END)) { perror(name); exit(2); }
  u32 n = (u32)ftell(f), whole = 1;
  rewind(f);
  file = malloc(n);
  if (fread(file, 1, n, f) != n) exit(2);
  fclose(f);
  for (u32 i = 0; i + 4 < n && pictures < 3999; i++) if (!file[i] && !file[i + 1] && file[i + 2] == 1) {
    int kind = file[i + 3] & 31, part = kind == 1 || kind == 5;
    if (whole && (!part || file[i + 4] & 0x80)) { at[pictures++] = i && !file[i - 1] ? i - 1 : i; whole = 0; }
    if (part) whole = 1;
    i += 3;
  }
  at[pictures] = n;
}

static long good, bad;
static unsigned sum;                                   /* so that all of a picture is read */
static int one(const u8 *p, u32 n)
{
  u8 *in = copy(p, n, SOFT_PADDING);
  soft_picture o;
  int r = soft_decode(in, (int)n, &o);
  if (r == 1) for (int i = 0; i < o.h; i++) for (int k = 0; k < o.w; k++) sum = sum * 31 + o.y[i * o.row + k] + o.u[i / 2 * o.uv_row + k / 2] + o.v[i / 2 * o.uv_row + k / 2];
  good += r == 1; bad += r < 0;
  free(in);
  return r;
}

static void play(void)
{
  for (int round = 0; round < 3; round++) {
    if (!soft_open()) { printf("it cannot be opened: %s\n", soft_said()); exit(1); }
    for (u32 i = 0; i < (round ? 10 : pictures); i++) one(file + at[i], at[i + 1] - at[i]);
    if (round != 1) closed("play");
  }
  if (bad || good < pictures) { printf("%ld of %u pictures decoded\n", good, pictures); exit(1); }
}

static void broken(u32 number)
{
  int in_a_row = 0;
  seed = number * 2654435761u | 1;
  if (!soft_open()) exit(1);
  for (u32 i = 0; i < 12; i++) {
    u32 n = at[i + 1] - at[i], from = any(n), few = any(60);
    u8 *p = copy(file + at[i], n, 0);
    switch (any(7)) {
    case 0: for (u32 k = 1 + any(6); k; k--) p[any(n)] = (u8)any(256); break;
    case 1: n = 5 + any(n - 5); break;                 /* cut off */
    case 2: for (u32 k = 1 + any(3); k; k--) p[any(n < 40 ? n : 40)] ^= (u8)(1u << any(8)); break;      /* in the settings, and in the picture's own */
    case 3: for (u32 k = 0; k < few && from + k < n; k++) p[from + k] = (u8)any(256); break;
    case 4: if (i) { free(p); continue; }              /* one is missing */
    }
    in_a_row = one(p, n) < 0 ? in_a_row + 1 : 0;
    free(p);
    if (in_a_row > 3) { closed("four broken ones"); in_a_row = 0; if (!soft_open()) exit(1); }
  }
  closed("broken");
}

static void nomem(long number)
{
  asked = 0; none_at = number;
  for (int tries = 0; tries < 2; tries++) if (soft_open()) for (u32 i = 0; i < 3; i++) if (one(file + at[i], at[i + 1] - at[i]) < 0) break;
  closed("no memory");
  none_at = 0;
}

static void parsers(const u8 *from, u32 n)
{
  h264_info i;
  h264_sps s;
  u8 *p = copy(from, n, 0), *q = copy(from, n, 0);
  char *text = malloc(80);
  h264_look(&i, p, n);
  if (i.sps) h264_read_sps(&s, i.sps, i.sps_bytes);
  h264_read_sps(&s, p, n);
  for (u32 k = 0, end; k + 4 < n; k = end) {           /* as the phone sends it, each unit with its length in front; the last one may be cut off */
    for (end = k + 4; end + 4 <= n && memcmp(p + end, "\0\0\0\1", 4); end++) ;
    if (end + 4 > n) end = n;
    u32 length = end - k - 4 + (any(9) ? 0 : any(300));
    for (int b = 0; b < 4; b++) q[k + (u32)b] = (u8)(length >> (24 - 8 * b));
  }
  h264_take(&i, q, n);
  hex_text(text, 80, p, n, 48); sum += (unsigned)strlen(text);
  free(text); free(q); free(p);
}
static void small(void)
{
  for (u32 i = 0; i < 40; i++) for (u32 cut = 0; cut < 60; cut++) { u32 n = at[i + 1] - at[i]; n = n > 700 ? 700 : n; if (cut < n) parsers(file + at[i], n - cut); }
  for (int cap = 0; cap < 60; cap++) {
    char *text = malloc((size_t)cap + !cap);
    fmt(text, cap, "%d %u %x %s %c %% %02x %5d", -5, 4000000000u, 0xABCDu, "text", 'c', 7, -12); if (cap) sum += (unsigned)strlen(text);
    fmt(text, cap, "%s %u", "a line that has no room", 4000000000u); if (cap) sum += (unsigned)strlen(text);
    free(text);
  }
#ifdef __ARM_NEON                                      /* convert.c is written for it */
  for (int w = 0; w < 330; w++) {
    size_t n = (size_t)w;
    u8 *y = calloc(1, n + 1), *u = calloc(1, n + 1), *both = malloc(2 * n + 1), *in = copy(y, w, 0), *in2 = copy(u, w, 0), *out = copy(both, 0, (u32)(2 * w));
    u32 *to = malloc(4 * n + 4);
    row_mixed(out, in, in2, w); row_colours(to, in, in2, w & ~15);
    for (int k = 0; k < 2 * w; k++) sum += out[k];
    for (int k = 0; k < (w & ~15); k++) sum += to[k];
    free(to); free(out); free(in2); free(in); free(both); free(u); free(y);
  }
#endif
}

/* ---- two fingers: DiPO.exe's list of the last 60 touches, and what the iPhone would be sent. The picture is drawn half as large as the iPhone knows it, so places are twice as far there ---- */
static touch list[60];
static int listed, area[4] = { 10, 56, 374, 428 };
static two_hand hand;
static u8 last[TWO_REPORT];
static u32 moved_at;                                   /* when the iPhone was last told of a move */
static int strict;                                     /* no taps beside a finger that is down: those come and go by themselves */
static int ups;                                        /* how often none was down any more */
static void rule(int ok, const char *what) { if (!ok) { printf("two fingers: %s\n", what); exit(1); } }
static void touched(u32 finger, u32 when, int down, int x, int y)
{
  if (x < 10 || x > 384 || y < 56 || y > 484) { x = 10; y = 56; down = 0; }
  if (listed == 60) memmove(list, list + 1, sizeof *list * (size_t)--listed);
  list[listed++] = (touch){ finger, when & 0xFFFF, (u32)down, (u32)x, (u32)y };
}
static int number(const u8 *r, int at) { return r[at] | r[at + 1] << 8; }
static int look(u32 now, int pressed)                  /* gives how many reports; `last` is the last of them */
{
  touch *t = (touch *)copy((u8 *)list, (u32)((size_t)listed * sizeof *t), 0);
  u8 (*out)[TWO_REPORT] = malloc(TWO_MOST * TWO_REPORT);
  int n = two_take(&hand, t, listed, now, pressed, area, 748, 856, out);
  rule(n >= 0 && n <= TWO_MOST, "more than there is room for");
  for (int i = 0; i < n; i++) {
    const u8 *r = out[i];
    rule(memcmp(last, r, TWO_REPORT), "the same twice");
    if (memcmp(last + 2, r + 2, 4) || memcmp(last + 8, r + 8, 4)) moved_at = now;
    rule(r[0] == 0 && r[6] == 1, "each has its own place");
    rule(!strict || !(last[1] && last[7]) || r[1] == r[7], "two go up at once");
    for (int s = 0; s < 12; s += 6) {
      rule(r[s + 1] <= 1 && number(r, s + 2) <= 748 && number(r, s + 4) <= 856, "a place that there is not");
      if (last[s + 1] && !r[s + 1]) rule(!memcmp(last + s + 2, r + s + 2, 4), "one goes up where it was last");
      if (!last[s + 1] && !r[s + 1]) rule(!memcmp(last + s + 2, r + s + 2, 4), "one that is up does not move");
    }
    memcpy(last, r, TWO_REPORT); ups += !r[1] && !r[7];
  }
  free(out); free(t);
  return n;
}
static void anew(void) { listed = 0; two_begin(&hand); memset(last, 0, sizeof last); last[6] = 1; }
static int is(int down, int x, int y, int down2, int x2, int y2) { return last[1] == down && number(last, 2) == x && number(last, 4) == y && last[7] == down2 && number(last, 8) == x2 && number(last, 10) == y2; }
static void two(void)
{
  u8 *d = malloc(TWO_DESC), out[TWO_REPORT];
  rule(two_describe(d, 748, 856) == TWO_DESC, "the description's length");
  for (int i = 0; i < TWO_DESC; i++) sum = sum * 31 + d[i];
  free(d);

  anew(); touched(1, 100000, 1, 110, 156); touched(1, 100010, 0, 110, 156); rule(!look(100016, 1), "what is there at the first look is not new");
  for (u32 t = 101000, i = 1; i < 40; t += 9973 * i++) {      /* over the end of the 16 bits, and with the old ones still in the list */
    touched(1, t, 1, 110, 156); rule(!look(t + 4, 0), "a tap waits for the page's word"); touched(1, t + 90, 0, 110, 156); rule(!look(t + 92, 0), "also when it is over");
    rule(look(t + 120, 1) == 2 && is(0, 200, 200, 0, 0, 0), "and comes with it, down and up"); rule(!look(t + 128, 0) && !look(t + 700, 0), "once");
  }
  u32 t = 9000000;                                     /* later than all of those */
  touched(1, t, 1, 110, 156); touched(1, t + 80, 0, 110, 156); look(t + 81, 0); rule(!look(t + 1700, 1), "an old tap does not come any more"); rule(!look(t + 2200, 0), "nor later");
  rule(!look(t += 5000, 1), "a press without a touch"); touched(1, t + 900, 1, 110, 156); rule(!look(t + 901, 0), "is not for the next touch"); touched(1, t + 950, 0, 110, 156); look(t + 951, 0);
  t += 2000; for (int i = 0; i < 10; i++) { touched(1, (t += 10), 1, 110 + 10 * i, 156); int n = look(t + 2, 0); rule(i < 2 ? !n : n >= 1, "a swipe goes as soon as it is one"); if (i == 2) rule(n == 2, "from its start"); }
  touched(1, t += 10, 0, 200, 156); rule(look(t, 0) == 1 && is(0, 380, 200, 0, 0, 0), "and up");
  t += 1000; for (int i = 0; i < 20; i++) { touched(1, (t += 10), 1, 110, 20 + 10 * i); rule(!look(t + 2, 0), "one that comes in from outside is the unit's own"); } touched(1, t += 10, 0, 110, 300); look(t, 0);

  t += 1000; touched(7, t, 1, 110, 156); rule(!look(t, 0), "one finger waits"); touched(9, t += 30, 1, 210, 256); rule(look(t, 0) == 2 && is(1, 200, 200, 1, 400, 400), "with a second one both go");
  touched(5, t += 10, 1, 300, 300); rule(!look(t, 0), "a third one waits"); touched(9, t += 10, 0, 210, 256); rule(look(t, 0) == 3 && is(1, 200, 200, 1, 580, 488), "until one goes up: both go up on the iPhone, and the two that are down begin anew");
  touched(7, t += 10, 1, 120, 156); touched(5, t, 1, 300, 300); rule(look(t, 0) >= 1 && last[1] && number(last, 2) == 220, "they go on");
  rule(two_lift(&hand, out) == 1 && !out[1] && !out[7] && number(out, 2) == 220, "lifted where they were"); rule(two_lift(&hand, out) == 0, "once");

  anew(); look(t, 0); for (int i = 0; i < 60; i++) touched(1 + (i & 1), t + (u32)i, 1, 100 + i, 100 + i);
  for (int i = 0; i < 9; i++) look(t + 80, 0);
  rule(is(1, 2 * (158 - 10), 2 * (158 - 56), 1, 2 * (159 - 10), 2 * (159 - 56)), "a look that comes late has all, in more than one");
  touched(1, t + 90, 0, 158, 158); touched(2, t + 90, 0, 159, 159); for (u32 i = 0; i < 15; i++) look(t + 91 + 8 * i, 0); rule(!last[1] && !last[7], "and their end");

  anew(); look(t = 4294900000u, 0);                    /* at random, also as all 32 bits of the clock begin anew */
  for (u32 i = 0; i < 60000; i++) {
    for (u32 k = any(4) ? any(3) : any(64); k; k--) touched(1 + any(any(9) ? 2 : 7), t - any(any(50) ? 9 : 70000), any(6) != 0, (int)any(420), (int)any(560));
    look(t, !any(20)); t += 1 + any(any(100) ? 16 : 70000);
    if (!any(500)) { int was = last[1] | last[7]; rule(two_lift(&hand, out) == was && !out[1] && !out[7], "lifted"); anew(); }
  }
  look(t, 0); look(t += 31000, 0); rule(!last[1] && !last[7], "one of which nobody says that it has gone goes up at last");
}

/* two fingers of a hand, 0 or 1 beside the middle of the picture, and what the car's screen makes of them: how far they are apart along x and y it always has right, but not always how they lean.
 * In dots of the iPhone, and in 1/256 of them; no sine is needed: each step turns the arrow from the first to the second by the same small angle. What it does here it did in a car */
enum { LOOK = 14, WRONG = 1 };                         /* ms from look to look; it says that they lean the other way */
static int hx, hy, hand_turned, told_turned, at_x = 200, at_y = 270;      /* the arrow; how far the hand, and what the iPhone knows, has turned in all, in 1/1024; the middle of the two */
static u32 now_;
static int half(int v) { return v >= 0 ? (v + 256) / 512 : -((-v + 256) / 512); }
static int told_x(void) { return number(last, 8) - number(last, 2); }
static int told_y(void) { return number(last, 10) - number(last, 4); }
static int bend(int ax, int ay, int bx, int by) { long long c = (long long)ax * by - (long long)ay * bx, d = (long long)ax * bx + (long long)ay * by; return ax * ax + ay * ay < 400 || bx * bx + by * by < 400 ? 0 : d > 0 ? (int)(c * 1024 / d) : 9999; }      /* nearer than 20 dots they have no direction */
static void hand_at(int x, int y) { hx = x * 256; hy = y * 256; hand_turned = told_turned = 0; }
static void moves(int turn, int longer)                /* by so many 1/256 */
{
  int x = hx, y = hy;
  hx += (-y * turn + x * longer) / 256; hy += (x * turn + y * longer) / 256;
  hand_turned += bend(x / 64, y / 64, hx / 64, hy / 64);
}
static void shown(int says)                            /* one look at them */
{
  int x = says == WRONG ? -half(hx) : half(hx), y = half(hy), was_x = told_x(), was_y = told_y(), both = last[1] && last[7], up = ups;
  touched(1, now_, 1, at_x - x / 2, at_y - y / 2); touched(2, now_, 1, at_x - x / 2 + x, at_y - y / 2 + y); look(now_, 0);
  if (both && up == ups) { int b = bend(was_x, was_y, told_x(), told_y()); told_turned += b; rule(b < 274 && b > -274, "a map never leaps: 15 degrees at most from look to look"); }
}
static void go_on(int looks, int turn, int longer, int says) { while (looks--) { now_ += LOOK; moves(turn, longer); shown(says); } }
static int as_far(void) { int x = told_x(), y = told_y(), a = 2 * half(hx), b = 2 * half(hy); long long d = (long long)x * x + y * y, e = (long long)a * a + b * b; return d - e < 6 * 860 && e - d < 6 * 860; }      /* 3 dots */
static void come(int alone, int says)                  /* the first one so many ms before the second */
{
  now_ += 1000;
  if (alone) { int x = says == WRONG ? -half(hx) : half(hx), y = half(hy); touched(1, now_, 1, at_x - x / 2, at_y - y / 2); look(now_, 0); now_ += (u32)alone; }
  shown(says); rule(last[1] && last[7] && told_x() == (says == WRONG ? -2 : 2) * half(hx) && told_y() == 2 * half(hy), "it begins where the screen has them");
}
static void leave(void) { now_ += LOOK; touched(1, now_, 0, 200, 270); touched(2, now_, 0, 200, 270); for (int i = 0; i < 20; i++) look(now_ += 8, 0); rule(!last[1] && !last[7], "and at the end both are up"); }
static int near_to(int a, int b) { return a - b < 60 && b - a < 60; }      /* 3.4 degrees */
static void turns(void)
{
  strict = 1; now_ = 50000000; anew(); look(now_, 0);
  /* one was there before the other, and they came down clear of each other: the screen knows, also when they go past each other. At rest each is exactly where it has it */
  for (int way = -1; way < 2; way += 2) for (int fast = 6; fast < 16; fast += 3) for (int k = 0; k < 8; k++) for (int far = 0; far < 3; far++) {
    static const int AT[8][2] = { { 80, -230 }, { 150, -200 }, { 200, -130 }, { 90, 230 }, { -85, 235 }, { -170, 170 }, { -230, -80 }, { 220, 90 } };
    memset(&hand.keep, 0, sizeof hand.keep); hand_at(AT[k][0] * (4 + far) / 4, AT[k][1] * (4 + far) / 4); come(40, 0); go_on(60, way * fast, 0, 0); go_on(9, 0, 0, 0);
    rule(told_x() == 2 * half(hx) && told_y() == 2 * half(hy) && !hand.keep.flips, "a screen that is right: as it says"); leave();
  }
  for (int left = 0; left < 2; left++) {               /* a right hand leans like "/", a left one like "\": that is learned from what is known */
    int m = left ? -1 : 1;
    memset(&hand.keep, 0, sizeof hand.keep);
    if (left) for (int i = 0; i < 4; i++) { hand_at(-150, -200); come(40, 0); leave(); }
    rule(two_likely(&hand) == -m, "which hand it is");
    for (int k = 0; k < 6; k++) {
      /* both come down at once, and it takes them the wrong way round: 0.3 seconds later it finds that out */
      hand_at(m * (60 + 20 * k), -170 + 10 * k); come(0, WRONG); go_on(12, m * 5, 6, WRONG); rule(told_turned < 20 && told_turned > -20 && hand_turned * m > 200, "it says what is not likely: that waits");
      go_on(8, m * 5, 6, WRONG); told_turned = hand_turned = 0; go_on(20, m * 5, 0, 0); go_on(9, 0, 0, 0); rule(near_to(told_turned, hand_turned) && as_far(), "it changes its mind: from there on as the hand"); leave();
      /* and the right way round: nobody waits */
      hand_at(m * (60 + 20 * k), -170 + 10 * k); come(0, 0); go_on(30, m * 5, 4, 0); go_on(9, 0, 0, 0); rule(told_x() == 2 * half(hx) && told_y() == 2 * half(hy), "it says what is likely: as it says"); leave();
      /* one above the other, and the hand turns to where it leans as is not likely, which the screen has right */
      hand_at(m * 4, -(260 + 15 * k)); come(20, 0); go_on(16, -m * 7, 0, 0); rule(told_turned < 90 && told_turned > -90, "it may be right, but that is not known yet"); go_on(22, 0, 0, 0);
      told_turned = hand_turned = 0; go_on(20, -m * 7, 0, 0); go_on(9, 0, 0, 0); rule(near_to(told_turned, hand_turned) && as_far(), "it has not changed its mind for long: then it is right"); leave();
      /* zoomed in, one above the other, and apart again: it has them the wrong way round, and finds that out */
      hand_at(m * 90, -280); come(40, 0); go_on(24, m * -2, -12, 0); go_on(9, 0, 0, 0); hand_turned = told_turned = 0; go_on(30, 0, 0, 0); rule(!told_turned, "at rest");
      go_on(14, m * 4, 14, WRONG); rule(told_turned < 90 && told_turned > -90, "as they part it says what is not likely"); go_on(30, 0, 5, 0); go_on(9, 0, 0, 0); rule(as_far(), "and then what is"); leave();
      /* far from each other, but one above the other for long: the same */
      hand_at(m * 120, -250 - 5 * k); come(40, 0); go_on(13, -m * 8, 0, 0); go_on(40, 0, 0, 0); hand_turned = told_turned = 0; go_on(14, m * 8, 0, WRONG); rule(told_turned < 90 && told_turned > -90 && hand_turned * m > 400, "for long above each other: it can only guess"); go_on(20, 0, 0, 0); rule(as_far(), "and changes its mind"); leave();
      /* it changes its mind to what is not likely, and a second later back */
      hand_at(m * 120, -250); come(0, 0); go_on(20, m * 4, 0, 0); go_on(9, 0, 0, 0); told_turned = 0; go_on(70, m * 1, 0, WRONG); rule(told_turned < 20 && told_turned > -20, "what it took back each time does not count");
      hand_turned = 0; go_on(20, -m * 4, 0, 0); go_on(9, 0, 0, 0); rule(near_to(told_turned, hand_turned) && as_far(), "and it goes on from there"); leave();
      /* it loses both for a moment, and has them the wrong way round afterwards */
      hand_at(m * 140, -260); come(40, 0); go_on(20, m * 3, 0, 0); now_ += LOOK; touched(1, now_, 0, 200, 270); touched(2, now_, 0, 200, 270); look(now_, 0); now_ += 24; shown(WRONG); told_turned = hand_turned = 0;
      go_on(20, m * 5, 0, WRONG); go_on(9, 0, 0, WRONG); rule(near_to(told_turned, hand_turned) && as_far(), "lost for a moment: they still lean as before"); leave();
    }
  }
  /* it gives each the number of the other, in the middle of it: the iPhone does not notice */
  memset(&hand.keep, 0, sizeof hand.keep); hand_at(200, -240); come(40, 0); go_on(9, 0, 0, 0); hx = -hx; hy = -hy; now_ += LOOK; { int x = told_x(), y = told_y(); shown(0); go_on(9, 0, 0, 0); rule(told_x() == x && told_y() == y, "their numbers are swapped, and not the fingers"); } leave();
  /* what is turned against the fingers would be beside the picture: it is moved inside, and is as far apart as they are */
  hand_at(4, -560); come(20, 0); go_on(18, -10, 0, 0); at_x = 295; at_y = 240; go_on(12, 0, 0, 0); rule(as_far(), "at the edge"); at_x = 100; go_on(12, 0, 0, 0); rule(as_far(), "at the other"); at_x = 200; at_y = 270; leave();
  /* both at the same place, as the screen sees it: they have no direction, and get one as they part */
  hand_at(0, 0); come(0, 0); go_on(5, 0, 0, 0); for (int i = 1; i < 20; i++) { hand_at(6 * i, -10 * i); now_ += LOOK; shown(0); } go_on(9, 0, 0, 0); rule(as_far(), "from the same place"); leave();
  /* not to be turned round: as the screen says, whatever that is */
  hand.keep.plain = 1; hand_at(90, -170); now_ += 1000; shown(WRONG); for (int i = 0; i < 60; i++) { now_ += LOOK; moves(5, 0); hand_turned = 0; last[7] = last[7]; int x = -half(hx), y = half(hy); if (i > 30) x = -x;
    touched(1, now_, 1, 200 - x / 2, 270 - y / 2); touched(2, now_, 1, 200 - x / 2 + x, 270 - y / 2 + y); look(now_, 0); if (i > 20 && i < 30) rule((told_x() < 0) == (x < 0), "plain: as the screen says"); }
  go_on(9, 0, 0, 0); rule(told_x() == 2 * half(hx) && told_y() == 2 * half(hy), "plain: exactly"); leave(); hand.keep.plain = 0;
  for (int i = 0; i < 3000; i++) {                     /* whatever it says */
    hand_at((int)any(600) - 300, (int)any(600) - 300); now_ += any(200);
    if (any(2)) { touched(1, now_, 1, 200 - half(hx) / 2, 270 - half(hy) / 2); look(now_, 0); now_ += any(60); }
    for (int k = 1 + (int)any(40); k; k--) { now_ += 1 + any(20); moves((int)any(41) - 20, hx > 80000 || hy > 80000 || hx < -80000 || hy < -80000 ? -9 : (int)any(21) - 10); shown(!any(4)); }
    leave();
  }
}

static int kept[4];                                    /* where the iPhone's two are */
static void keep(void) { for (int i = 0; i < 4; i++) kept[i] = number(last, (i & 2 ? 8 : 2) + 2 * (i & 1)); }
static int within(int dots) { for (int i = 0; i < 4; i++) { int d = number(last, (i & 2 ? 8 : 2) + 2 * (i & 1)) - kept[i]; if (d > dots || d < -dots) return 0; } return 1; }
static void places(int a, int b, int c, int d) { touched(1, now_, 1, a, b); touched(2, now_, 1, c, d); look(now_, 0); }
static void lifts(void)
{
  strict = 1; now_ = 90000000; anew(); look(now_, 0); now_ += 1000;
  /* at rest, but for a dot. As they come off, first the one and then the other, their shadows change */
  for (int who = 1; who < 4; who++) for (int rest = 6; rest < 30; rest += 5) for (int far = 3; far < 15; far += 3) {
    places(140, 330, 250, 220); for (int i = 1; i < 12; i++) { now_ += LOOK; places(140 - 4 * i, 341, 250 + 5 * i, 231 - i); }
    for (int i = 0; i < rest; i++) { now_ += LOOK; places(96 - (int)any(2), 341, 305, 220 + (int)any(2)); }
    keep();
    for (int i = 1; i < 4; i++) { now_ += 7; places(96 + (who & 1) * far * i / 3, 341, 305 - (who >> 1) * far * i / 3, 220 + (who >> 1) * far * i / 3); }
    now_ += 7; touched(1, now_, 0, 200, 270); touched(2, now_, 1, 305 - far, 220 + far); look(now_, 0); u32 off = now_, up = 0;
    for (int i = 0; i < 30; i++) { now_ += 8; if (i == 3) touched(2, now_, 0, 200, 270); else if (i < 3) touched(2, now_, 1, 305 - far, 220 + far); look(now_, 0); if (!up && !last[1]) up = now_; }
    rule(within(6), "what comes as they go is not told"); rule(up && !last[7] && up - off <= 112 && up - moved_at >= 90, "they are held for a moment, and then both go up"); now_ += 300;
  }
  /* fast to the end: that is a push, and they go up at once. A little slower: they are held */
  for (int step = 2; step < 12; step++) {
    places(180, 330, 220, 220); for (int i = 1; i < 14; i++) { now_ += LOOK; places(180 - step * i, 330, 220 + step * i, 220); }
    now_ += LOOK; touched(1, now_, 0, 200, 270); touched(2, now_, 1, 220 + step * 14, 220); look(now_, 0); rule(step > 2 ? !last[1] && !last[7] : last[1] && last[7], step > 2 ? "a push" : "not a push");
    rule(step < 3 || number(last, 2) == 2 * (180 - step * 13 - 10), "with its last move"); u32 off = now_, up = 0;
    for (int i = 0; i < 20; i++) { look(now_ += 8, 0); if (!up && !last[1]) up = now_; } rule(step > 2 || (up - off >= 80 && up - off < 112), "that long"); touched(2, now_, 0, 200, 270); look(now_, 0); now_ += 300;
  }
  /* slow, and without a stop: the iPhone gets that evenly, and not far behind */
  for (int every = 1; every < 6; every++) {
    int before = 0; places(180, 330, 220, 220); for (int i = 1; i < 20; i++) { now_ += LOOK; places(180 - 4 * i, 330, 220 + 4 * i, 220); } for (int i = 0; i < 9; i++) { now_ += LOOK; places(104, 330, 296, 220); }
    for (int i = 0; i < 100; i++) {
      int x = 104 - i / every / 2, was = number(last, 2); now_ += LOOK; places(x, 330, 296, 220); int d = number(last, 2) - 2 * (x - 10), s = was - number(last, 2);
      rule(d >= 0 && d <= 8, "a slow move: not far behind"); rule(s >= 0 && s <= 6, "without a leap, and never back"); before = s;
    }
    (void)before; now_ += LOOK; touched(1, now_, 0, 200, 270); touched(2, now_, 0, 200, 270); for (int i = 0; i < 20; i++) look(now_ += 8, 0); rule(!last[1] && !last[7], "and up"); now_ += 300;
  }
  /* one goes, and the other goes on by itself: that is another touch, from where it is then */
  places(140, 330, 250, 220); for (int i = 0; i < 12; i++) { now_ += LOOK; places(140, 330, 250, 220); } now_ += LOOK; touched(1, now_, 0, 200, 270); touched(2, now_, 1, 250, 220); look(now_, 0);
  for (int i = 0; i < 9; i++) { now_ += LOOK; touched(2, now_, 1, 250 + i, 220); look(now_, 0); } rule(!last[1] && !last[7], "both are up");
  for (int i = 0; i < 9; i++) { now_ += LOOK; touched(2, now_, 1, 258 + 4 * i, 220); look(now_, 0); } rule(last[1] && !last[7] && number(last, 2) == 2 * (290 - 10) && number(last, 4) == 328, "it goes on, as the only one");
  touched(3, now_ += LOOK, 1, 150, 400); touched(2, now_, 1, 292, 220); look(now_, 0); rule(last[1] && last[7] && number(last, 8) == 280, "and with a third one it is two again");
  touched(3, now_ += LOOK, 0, 200, 270); touched(2, now_, 0, 200, 270); for (int i = 0; i < 20; i++) look(now_ += 8, 0); rule(!last[1] && !last[7], "both are gone"); now_ += 300;
  /* one goes, and with the page's word a second one that came in from outside: gone in the next look, the two go up at once */
  touched(1, now_, 1, 140, 330); look(now_, 1); touched(2, now_ += LOOK, 0, 10, 56); look(now_, 0); touched(2, now_ += LOOK, 1, 250, 220); look(now_, 0); rule(last[1] && !last[7], "it may be the unit's own"); look(now_, 1); rule(last[1] && last[7], "it is not");
  touched(1, now_ += LOOK, 0, 200, 270); for (int i = 0; i < 20; i++) look(now_ += 8, 0); rule(!last[1] && !last[7], "both are up"); touched(2, now_, 0, 200, 270); look(now_, 0); now_ += 300;
  /* one finger: at rest, and off. It goes up where it was, and at once */
  touched(1, now_, 1, 140, 220); look(now_, 1); for (int i = 0; i < 12; i++) { touched(1, now_ += LOOK, 1, 140 + 3 * i, 220); look(now_, 0); } for (int i = 0; i < 9; i++) { touched(1, now_ += LOOK, 1, 173, 220); look(now_, 0); }
  rule(last[1] && number(last, 2) == 326, "where it is"); for (int i = 1; i < 4; i++) { touched(1, now_ += 7, 1, 173 + 3 * i, 220); look(now_, 0); } touched(1, now_ += 7, 0, 200, 270); look(now_, 0); rule(!last[1] && number(last, 2) <= 330, "one finger too"); now_ += 300;
  /* what the log is told, and no more than there is room for; and how it ended */
  hand.end.news = 0; hand.looks = 0; touched(1, now_, 1, 100, 200); look(now_, 0); touched(2, now_ += 40, 1, 300, 330); look(now_, 0); rule(hand.both && hand.alone == 40, "how long the first one was alone");
  int looks = 0; for (int i = 0; i < 30; i++) { touched(1, now_ += 18, 1, 101 + i, 200); look(now_, 0); looks = hand.looks; } rule(looks == TWO_LOOKS && hand.look[1].x == 398 && hand.look[1].y == 260 && hand.look[1].ms == 18 && !hand.look[1].other, "what the log is told, and no more than there is room for");
  touched(1, now_ += 18, 0, 200, 270); look(now_, 0); rule(hand.end.news == 1 && !hand.end.fast, "one went"); touched(2, now_ += 60, 0, 200, 270); look(now_, 0); rule(hand.end.news == 3 && hand.end.after == 60 && !hand.end.further, "and then the other");
}

int main(int argc, char **argv)
{
  if (argc < 3) return 2;
  const char *what = argv[1];
  u32 from = argc > 3 ? (u32)atoi(argv[3]) : 0, count = argc > 4 ? (u32)atoi(argv[4]) : 0;
  load(argv[2]);
  if (!strcmp(what, "play")) play();
  if (!strcmp(what, "broken")) for (u32 i = from; i < from + count; i++) broken(i);
  if (!strcmp(what, "nomem")) for (u32 i = from; i < from + count; i++) nomem((long)i);
  if (!strcmp(what, "small")) small();
  if (!strcmp(what, "fingers")) two();
  if (!strcmp(what, "turns")) turns();
  if (!strcmp(what, "lifts")) lifts();
  if (!strcmp(what, "leak")) { char *volatile left = malloc(100); left = 0; (void)left; }
  if (!strcmp(what, "late")) { u8 *p = av_malloc(100); sum += p[101]; closed(what); }
  printf("%u pictures in the file; %ld decoded, %ld broken; %x\n", pictures, good, bad, sum);
  free(file);
  return 0;
}
