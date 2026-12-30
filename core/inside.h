/* inside.h - what inside.c, which runs in the unit's DiPO.exe, and map.c, which runs in Lysview, have in common */
#pragma once
#include "two.h"

enum { INSIDE_MAGIC = 0x50414DA1, INSIDE_ROOM = 512 << 10, INSIDE_RING = 1 << 20, INSIDE_SETTINGS = 512 };      /* the magic is raised with every change of this file or of inside.c */
enum { INSIDE_KNOWN = 4, INSIDE_WORDS = 24, INSIDE_NUMBERS = 3 };      /* adapters that are known; the words that who_is() looks for, the first few of them with their numbers */
enum { HOOK_INFO, HOOK_SESSION, HOOK_SETUP, HOOKS };
enum { DO_THREAD, DO_WAIT, DO_CLOSE, DO_BAD, DO_SLEEP, DO_ACCEPT, DO_RECV, DO_CLOSESOCKET, DO_IOCTL, DO_SELECT, DOES };
/* two fingers, see two_fingers() in inside.c. How the one that connects is told: with the car's touch screen changed, or with one beside it; and why so, see way_for() */
enum { TWO_INSTEAD = 1, TWO_BESIDE };
enum { FOR_IPHONE, FOR_UNKNOWN, FOR_ADAPTER, FOR_OLDER };
enum { IOS_TWO = 26 };                                 /* an iPhone's maps take two fingers from this iOS on */
enum { AT_START, AT_LIST, AT_SCREEN, AT_COUNT, AT_OFFER, TWO_DONE };      /* how far it came: the list of the car's devices, its touch screen, how references are counted, the new list */
enum { N_DEVICES, N_DESCRIPTOR, N_NAME, N_DISPLAY, N_PRODUCT, N_VENDOR, N_COUNTRY, N_SEND, N_REPORT, N_OWN, NAMES };      /* N_NAME to N_COUNTRY: what a changed entry has from the car's */
enum { TWO_DEVICES = 6, TWO_WORDS = 16, TWO_FRONT = 4, TWO_THINGS = 64 };
typedef struct { u32 object, words[TWO_WORDS], at, bytes; u8 first[160]; } two_seen;      /* a description in the car's list: the library's object, its words from TWO_FRONT before it on, and what it holds */

typedef struct {
  /* written by Lysview before anything runs */
  u32 magic, bytes;                                    /* bytes: of all, the buffers too */
  u32 lib;                                             /* where DipoClient.dll is */
  u32 thunk[HOOKS][4];                                 /* ARM: ldr ip, [pc]; ldr pc, [pc]; this structure; the function */
  u32 does[DOES];                                      /* functions of coredll.dll and ws2.dll, which are at the same place in every program */
  u32 reader;                                          /* where inside_reader is there: a function's address in the code itself would be Lysview's */
  u32 width, height, wide_mm, high_mm, fps;
  u32 safe[4];                                         /* x, y, width, height of what can be seen between the gauges */
  u8 *room, *ring;
  char key_url[12], key_features[20], alt[12], id[40];
  char areas[12], key_first[16], key_x[16], key_y[16], key_safe[12], show[8];
  /* written by Lysview at any time */
  volatile u32 on, key_wanted;                         /* on: when Lysview was last heard of, by the clock that all programs share; 0: no second screen is wanted */
  char url[96];
  /* written inside */
  volatile u32 infos, sessions, setups, asked, came, ended, bad, port, error, sealed;
  u32 session, thread, listener, conn;
  u32 aes[16], chacha[72];                             /* the library's: 0x2C and 0xEC bytes */
  u8 key[32], iv[16], nonce[8], head[128];
  volatile u32 settings_bytes;
  u8 settings[INSIDE_SETTINGS];                        /* the stream's last ones, for a Lysview that starts later */
  volatile u32 put;                                    /* counts all bytes ever put into the ring: { bytes, kind }, then the data, filled up to 4 */
  volatile u32 start;                                  /* what it was when this stream came */
  /* last, so that nothing above moves: the library's functions work on aes to nonce, which have been at multiples of 16 in every car so far */
  u32 clock;                                           /* GetTickCount, as in `does` */
  /* one answer for each connection, see offers() */
  u32 offered, decided, by;                            /* what it is; when that was decided, 0: not yet; and who has had it, BY_ in inside.c */
  /* who connects, see who_is() */
  char words[INSIDE_WORDS][24];                        /* written by Lysview */
  volatile u32 not_for[INSIDE_KNOWN];                  /* written by Lysview at any time: those that are told of one screen only */
  volatile u32 who, left_out, has, number[INSIDE_NUMBERS], from_mac;      /* of the one that connected last. left_out: it is one of those */
  volatile u32 mixed;                                  /* written by Lysview: `sessions` when it saw that this one mixes up the two screens */
  /* two fingers */
  volatile u32 two;                                    /* written by the app at any time: 1: the next one is told */
  u32 state;                                           /* where DiPO.exe keeps how far the connection is; 4: it is there */
  u32 sender_at;                                       /* where inside_sender is */
  char names[NAMES][16];
  u32 desc_bytes; u8 desc[(TWO_DESC + 3) & ~3];
  volatile u32 told_two, tried, step, gets, devices, sends, send_errors, send_error, skipped, why;      /* told_two: how the one that is connected was told; the rest is for the log */
  two_seen seen[TWO_DEVICES];
  u32 count_at, count_by, bytes_in;                    /* which of an object's words counts its references, and in what steps; where in it the bytes are, 0: elsewhere */
  u32 newest, sender, name, hold[2], holds;            /* the session; the thread; the touch screen's uuid, which is in a list of ours so that it stays */
  volatile u32 put_two, taken_two;                     /* reports: written by the app, taken by the thread */
  u8 report[TWO_THINGS][TWO_REPORT], sent[TWO_THINGS][TWO_REPORT];
  u32 desc_thing[TWO_WORDS + (TWO_DESC + 3) / 4], thing[TWO_THINGS][TWO_WORDS + TWO_REPORT / 4];      /* data objects, made after the car's own */
  /* which screen is which, see labels() in inside.c */
  char key_uid[4], key_kinds[12], cluster[20];
  volatile u32 labelled;                               /* 1: whoever asked last was told that too */
} inside;

#ifdef __cplusplus
extern "C" {
#endif
void inside_begin(void), inside_end(void);
void inside_info(void), inside_session(void), inside_setup(void);
u32 inside_reader(inside *p), inside_sender(inside *p);
#ifdef __cplusplus
}
#endif
