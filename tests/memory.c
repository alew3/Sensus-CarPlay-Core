/* memory.c - what of the core needs no Windows, for test_memory.py to run under Valgrind: FFmpeg's decoder with h264/decoder.c, the parsers, the log's text
 * and the colours. They are used as core/video.c and core/log.c use them, and each block ends where what is in it ends.
 *
 *   memory play FILE               every picture; closed, and opened anew without
 *   memory broken FILE from count  with damage of all kinds, each time another; closed after four broken pictures, as video.c does
 *   memory nomem FILE from count   the request for memory with that number gets none
 *   memory small FILE              the parsers, the text and the colours
 *   memory fingers FILE            two fingers: what comes of touches, by the rules and at random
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
    rule(r[0] == 0 && r[6] == 1, "each has its own place");
    for (int s = 0; s < 12; s += 6) {
      rule(r[s + 1] <= 1 && number(r, s + 2) <= 748 && number(r, s + 4) <= 856, "a place that there is not");
      if (last[s + 1] && !r[s + 1]) rule(!memcmp(last + s + 2, r + s + 2, 4), "one goes up where it was last");
      if (!last[s + 1] && !r[s + 1]) rule(!memcmp(last + s + 2, r + s + 2, 4), "one that is up does not move");
    }
    memcpy(last, r, TWO_REPORT);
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
  touched(5, t += 10, 1, 300, 300); rule(!look(t, 0), "a third one waits"); touched(9, t += 10, 0, 210, 256); rule(look(t, 0) == 2 && is(1, 200, 200, 1, 580, 488), "until one goes up");
  touched(7, t += 10, 1, 120, 156); rule(look(t, 0) >= 1 && last[1] && number(last, 2) == 220, "the other one goes on");
  rule(two_lift(&hand, out) == 1 && !out[1] && !out[7] && number(out, 2) == 220, "lifted where it was"); rule(two_lift(&hand, out) == 0, "once");

  anew(); look(t, 0); for (int i = 0; i < 60; i++) touched(1 + (i & 1), t + (u32)i, 1, 100 + i, 100 + i);
  for (int i = 0; i < 9; i++) look(t + 80, 0);
  rule(is(1, 2 * (158 - 10), 2 * (158 - 56), 1, 2 * (159 - 10), 2 * (159 - 56)), "a look that comes late has all, in more than one");
  touched(1, t + 90, 0, 158, 158); touched(2, t + 90, 0, 159, 159); look(t + 91, 0); rule(!last[1] && !last[7], "and their end");

  anew(); look(t = 4294900000u, 0);                    /* at random, also as all 32 bits of the clock begin anew */
  for (u32 i = 0; i < 60000; i++) {
    for (u32 k = any(4) ? any(3) : any(64); k; k--) touched(1 + any(any(9) ? 2 : 7), t - any(any(50) ? 9 : 70000), any(6) != 0, (int)any(420), (int)any(560));
    look(t, !any(20)); t += 1 + any(any(100) ? 16 : 70000);
    if (!any(500)) { int was = last[1] | last[7]; rule(two_lift(&hand, out) == was && !out[1] && !out[7], "lifted"); anew(); }
  }
  look(t, 0); look(t += 31000, 0); rule(!last[1] && !last[7], "one of which nobody says that it has gone goes up at last");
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
  if (!strcmp(what, "leak")) { char *volatile left = malloc(100); left = 0; (void)left; }
  if (!strcmp(what, "late")) { u8 *p = av_malloc(100); sum += p[101]; closed(what); }
  printf("%u pictures in the file; %ld decoded, %ld broken; %x\n", pictures, good, bad, sum);
  free(file);
  return 0;
}
