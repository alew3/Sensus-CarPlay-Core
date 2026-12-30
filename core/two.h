/* two.h - two fingers on CarPlay's picture, to zoom a map: from the touches that DiPO.exe keeps to what the iPhone is sent for both at once. Nothing of
 * Windows is in here, so tests/memory.c can run it. How the iPhone learns that there are two: two_fingers() in inside.c. */
#pragma once
#include "util.h"

typedef struct { u32 finger, time, down, x, y; } touch;      /* as DiPO.exe keeps the last 60. time: the lowest 16 bits of the unit's clock; what is outside the picture is "up, in its corner" */
enum { TWO_DESC = 133, TWO_REPORT = 12, TWO_LIST = 64, TWO_HANDS = 4, TWO_MOST = 32, TWO_PAST = 20, TWO_LOOKS = 24 };

typedef struct { int x, y; } two_spot;
typedef struct {
  u32 finger, seen, began, outside;                    /* its number; when it was last heard of, when it came down, and when it was last outside the picture */
  int from_x, from_y, x, y;                            /* where it came down, and where the screen says that it is */
  int state, came_in, slot;
} two_finger;
typedef struct {                                       /* two that are down together: see leans() in two.c. -1: like "/", 1: like "\" */
  int lean, says;                                      /* how they lean, and how they do by the screen's last word */
  int open, close; u32 since;                          /* 1, 2: the screen can only guess how they lean; they are above each other, or beside; since when that is so, or is not so any more */
  two_spot d, turn, told;                              /* from the first to the second as they lean; by how much the iPhone's two are turned against that, and which way those point, both as arrows of length 1 << 14 */
  int stiff; u32 ended;                                /* the iPhone's two are not turned at the moment; when the two were not both down any more */
} two_pair;
typedef struct { short x, y; u8 ms, other; } two_look; /* for the log: from the first finger to the second as the screen says, how long after the look before, and 1: they lean the other way, 2: they are not turned at the moment */
typedef struct {
  touch had[TWO_LIST];                                 /* DiPO.exe's list at the last look */
  int n;                                               /* how many; -1: there was no look yet */
  two_finger f[TWO_HANDS];
  int press;                                           /* the page has said that it was pressed, and it is not known by which finger yet */
  u32 press_at;
  u8 is[TWO_REPORT], said[TWO_REPORT];                 /* for each of the two its number, 1 while it touches, x, y: as it is, and as it was sent last */
  int w, h;                                            /* how far x and y go */
  two_spot aim[2];                                     /* where the iPhone's two should be */
  struct { u32 time; two_spot at[2]; } past[TWO_PAST]; u32 pasts;      /* and where that was before, look by look */
  int late; u32 fast_at, still_at;                     /* by how many ms the iPhone is told later; since when they are not slow; when it was last told of a move: see follow() in two.c */
  int both, alone;                                     /* the two are down, and `pair` is of them; the first one was down so long before the second, in ms */
  two_pair pair;
  u32 lift_at, parted;                                 /* when both go up on the iPhone; when the first of the two went up on the glass */
  two_look look[TWO_LOOKS]; int looks; u32 look_at;    /* the caller takes them, and sets looks to 0 */
  struct { int news, fast, off, after, further; } end; /* how it ended, for the log: news 1: not both any more, 2: nor the other one, 4: that one goes on by itself. The caller sets it to 0 */
  struct { int plain, side, flips; } keep;             /* plain, set by the caller: 1: each finger is as the screen says. How the hand leans mostly, see leans(); how often the screen has changed its mind */
} two_hand;

int two_likely(const two_hand *s);                    /* how the hand leans mostly: -1 like "/", 1 like "\" */
int two_describe(u8 *d, int w, int h);                 /* a touch screen that sends two fingers at once, as the HID standard describes one. Gives its bytes, TWO_DESC */
void two_begin(two_hand *s);                           /* `keep` stays */
/* One look at DiPO.exe's list: gives how many reports have to be sent, in `out`, which has room for TWO_MOST. pressed: the page has just said that it was;
 * area: x, y, width, height of the picture on the screen; w, h: what two_describe() was given */
int two_take(two_hand *s, const touch *t, int n, u32 now, int pressed, const int *area, int w, int h, u8 (*out)[TWO_REPORT]);
int two_lift(two_hand *s, u8 *out);                    /* the picture goes: 1: a finger was down, and `out` says that it is not any more */
