/* two.h - two fingers on CarPlay's picture, to zoom a map: from the touches that DiPO.exe keeps to what the iPhone is sent for both at once. Nothing of
 * Windows is in here, so tests/memory.c can run it. How the iPhone learns that there are two: two_fingers() in inside.c. */
#pragma once
#include "util.h"

typedef struct { u32 finger, time, down, x, y; } touch;      /* as DiPO.exe keeps the last 60. time: the lowest 16 bits of the unit's clock; what is outside the picture is "up, in its corner" */
enum { TWO_DESC = 133, TWO_REPORT = 12, TWO_LIST = 64, TWO_HANDS = 4, TWO_MOST = 32 };

typedef struct {
  u32 finger, seen, began, outside;                    /* its number; when it was last heard of, when it came down, and when it was last outside the picture */
  int from_x, from_y, x, y;                            /* where it came down, and where it is */
  int state, came_in, slot;
} two_finger;
typedef struct {
  touch had[TWO_LIST];                                 /* DiPO.exe's list at the last look */
  int n;                                               /* how many; -1: there was no look yet */
  two_finger f[TWO_HANDS];
  int press;                                           /* the page has said that it was pressed, and it is not known by which finger yet */
  u32 press_at;
  u8 is[TWO_REPORT], said[TWO_REPORT];                 /* for each of the two its number, 1 while it touches, x, y: as it is, and as it was sent last */
} two_hand;

int two_describe(u8 *d, int w, int h);                 /* a touch screen that sends two fingers at once, as the HID standard describes one. Gives its bytes, TWO_DESC */
void two_begin(two_hand *s);
/* One look at DiPO.exe's list: gives how many reports have to be sent, in `out`, which has room for TWO_MOST. pressed: the page has just said that it was;
 * area: x, y, width, height of the picture on the screen; w, h: what two_describe() was given */
int two_take(two_hand *s, const touch *t, int n, u32 now, int pressed, const int *area, int w, int h, u8 (*out)[TWO_REPORT]);
int two_lift(two_hand *s, u8 *out);                    /* the picture goes: 1: a finger was down, and `out` says that it is not any more */
