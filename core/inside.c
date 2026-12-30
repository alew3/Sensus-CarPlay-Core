/* inside.c - a second screen for CarPlay: the iPhone's map for the driver display. This file's code does not run in Lysview: map.c copies it
 * into the unit's DiPO.exe.
 *
 * An iPhone draws a map of its own for a car's instrument cluster, whatever is open on the middle screen, if the car names a second screen in
 * its answer to /info. It then asks (SETUP) for a stream of type 111 beside the main one, 110. The unit's DipoClient.dll knows 110 only, and
 * leaves 111 unanswered. It keeps two pointers to functions in its server, and one in each session, which it calls on the way:
 *
 *   inside_info:     while it puts the answer to /info together, for its last entry: the second screen is added
 *   inside_session:  a phone has connected: the session's pointer is set
 *   inside_setup:    just before it answers a SETUP: the answer for 111 is added, with a port, at which reader() waits for the stream
 *
 * And a touch screen for two fingers, which has nothing to do with the map but needs the first of these: see two_fingers().
 *
 * No code of the unit is changed. The stream's key and its decryption are the library's own functions. What was read goes into a ring in this
 * memory, from where map.c takes it.
 *
 * Rules here: no variable, no text and no function from outside this file, as nothing of Lysview is there. All that is needed is in `inside`.
 * Offsets are those of the DipoClient.dll of an IHU 3.2, which map.c checks. */
#include "inside.h"

#define HERE __attribute__((section(".text$in_m"), used))
#define LIB(at) (p->lib + (at))
#define FN(type, at) ((type)(at))
#define MEM(at) (*(volatile u32 *)(at))
typedef u32 (*f1)(u32); typedef u32 (*f2)(u32, u32); typedef u32 (*f3)(u32, u32, u32); typedef u32 (*f4)(u32, u32, u32, u32);
typedef u64 (*g3)(u32, u32, u32); typedef u32 (*f5)(u32, u32, u32, u32, u32); typedef u32 (*f6)(u32, u32, u32, u32, u32, u32); typedef u32 (*f7)(u32, u32, u32, u32, u32, u32, u32);

/* the library's words, as it keeps them, and its functions */
enum { K_DISPLAYS = 0x7E460, K_TYPE = 0x7E14C, K_UUID = 0x7E39C, K_FPS = 0x82050, K_WIDE = 0x82038, K_HIGH = 0x82020, K_WIDTH = 0x8200C, K_HEIGHT = 0x81FF4,
  K_FEATURES = 0x7EC34, K_STREAMS = 0x7E8F8, K_ID = 0x7FC48, K_PORT = 0x81A98, K_EXTENDED = 0x7F5CC, K_VEHICLE = 0x7F410, K_FORCE_KEY = 0x811AC, K_PARAMS = 0x7F38C, K_URL = 0x80BFC };
enum { DICT_NEW = 0x1CA60, DICT_KEYS = 0x82E90, DICT_VALUES = 0x82EA8, DICT_GET = 0x1CAD4, DICT_SET = 0x1CAF8, DICT_TYPE = 0x1CA5C, DICT_TYPED = 0x26160, DICT_NUMBER = 0x26118, DICT_SET_NUMBER = 0x2762C,
  LIST_NEW = 0x1C6D0, LIST_VALUES = 0x82E68, LIST_ADD = 0x1C768, LIST_COUNT = 0x1C720, LIST_TYPE = 0x1C614, LIST_TYPED = 0x25D54, TEXT_NEW = 0x1CCA4, RELEASE = 0x1C5E4,
  ADD_STREAM = 0xBEF0, LISTEN = 0x543E4, KEY_OLD = 0x18580, KEY_NEW = 0xC248, AES_BEGIN = 0x2ADD0, AES_RUN = 0x2A864, AES_END = 0x2AA70,
  CHACHA_BEGIN = 0x2C264, CHACHA_ALSO = 0x2C878, CHACHA_RUN = 0x2C920, CHACHA_END = 0x2CAF0, SEND_COMMAND = 0xE470 };
enum { S_SETUP = 0x48, S_FAMILY = 0x94, S_KEY = 0x11C, S_PAIRED = 0x310 };      /* of a session: the function called before the answer; the network's kind; its keys */
enum { NO_SOCKET = -1, MAP_STREAM = 111, OP_PICTURE = 0, OP_SETTINGS = 1, UTF8 = 0x08000100 };
enum { SAME_MS = 5000 };                               /* a /info this long after a connection's first question is of the next one */
enum { BY_SETUP = 1, BY_INFO = 2 };
enum { GONE_MS = 15000 };                              /* Lysview is heard of once a second, but calls that DiPO.exe does not answer can hold it up for 13 */
#define FIONBIO 0x8004667Eu

/* Where the library calls: r0 to r11 and lr are kept, the C function gets them and says where to go on. 0: back, with r0 as it has set it. */
#define HOOK(name, does) \
  __attribute__((naked, section(".text$in_m"), used)) void name(void) { \
    __asm__("push {r0-r11, lr}\n mov r4, sp\n bic r5, r4, #7\n mov sp, r5\n mov r1, r4\n mov r0, r12\n bl " #does "\n mov sp, r4\n mov r12, r0\n cbz r0, 1f\n pop {r0-r11, lr}\n bx r12\n 1: pop {r0-r11, pc}\n"); }

__attribute__((naked, section(".text$in_a"), used)) void inside_begin(void) { __asm__("bx lr\n"); }      /* the linker sorts by what is behind the $ */
__attribute__((naked, section(".text$in_z"), used)) void inside_end(void) { __asm__("bx lr\n"); }

HERE static u32 dictionary(inside *p) { return FN(f4, LIB(DICT_NEW))(0, 0, LIB(DICT_KEYS), LIB(DICT_VALUES)); }
HERE static u32 text(inside *p, const char *s) { return FN(f3, LIB(TEXT_NEW))(0, (u32)s, UTF8); }
HERE static void drop(inside *p, u32 thing) { if (thing) FN(f1, LIB(RELEASE))(thing); }
HERE static void number(inside *p, u32 dict, u32 key, u32 v) { FN(f4, LIB(DICT_SET_NUMBER))(dict, LIB(key), v, 0); }
HERE static void word(inside *p, u32 dict, u32 key, const char *s)
{
  u32 t = text(p, s);
  if (t) FN(f3, LIB(DICT_SET))(dict, key, t);
  drop(p, t);
}
HERE static void number_as(inside *p, u32 dict, const char *name, u32 v)      /* under a word that the library does not have */
{
  u32 key = text(p, name);
  if (key) FN(f4, LIB(DICT_SET_NUMBER))(dict, key, v, 0);
  drop(p, key);
}
HERE static u32 area(inside *p, u32 x, u32 y, u32 w, u32 h)
{
  u32 d = dictionary(p);
  if (d) { number_as(p, d, p->key_x, x); number_as(p, d, p->key_y, y); number(p, d, K_WIDTH, w); number(p, d, K_HEIGHT, h); }
  return d;
}
/* The iPhone puts the turn card and the middle of the map into the safe area; the map itself fills the whole picture. One that is as wide as the
 * picture has room for a column at the side, and the map's middle moves away from it. */
HERE static int areas(inside *p, u32 screen)
{
  u32 whole = area(p, 0, 0, p->width, p->height), safe = area(p, p->safe[0], p->safe[1], p->safe[2], p->safe[3]);
  u32 list = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), key = text(p, p->areas), key_safe = text(p, p->key_safe);
  int ok = whole && safe && list && key && key_safe;
  if (ok) {                                            /* all or nothing: with half of it an iPhone does not stay */
    FN(f3, LIB(DICT_SET))(whole, key_safe, safe); FN(f2, LIB(LIST_ADD))(list, whole); FN(f3, LIB(DICT_SET))(screen, key, list);
    number_as(p, screen, p->key_first, 0);
  }
  drop(p, key_safe); drop(p, key); drop(p, list); drop(p, safe); drop(p, whole);
  return ok;
}
HERE static void features(inside *p, u32 dict, u32 key)      /* the list ["altScreen", "viewAreas"] under that key, unless there is something already */
{
  if (!key || FN(f2, LIB(DICT_GET))(dict, key)) return;
  u32 list = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), t = text(p, p->alt), t2 = text(p, p->areas);
  if (list && t && t2) { FN(f2, LIB(LIST_ADD))(list, t); FN(f2, LIB(LIST_ADD))(list, t2); FN(f3, LIB(DICT_SET))(dict, key, list); }
  drop(p, t2); drop(p, t); drop(p, list);
}
HERE static u32 a_list(inside *p, u32 dict, u32 key)
{
  int e = 0;
  u32 list = dict ? FN(f4, LIB(DICT_TYPED))(dict, LIB(key), FN(u32 (*)(void), LIB(LIST_TYPE))(), (u32)&e) : 0;
  return e ? 0 : list;
}

/* An adapter for CarPlay without a cable has to find out which of the two screens is which. One in a car took the second for the first. A real Audi says of its second screen
 * that its stream is the one of type 111 and that it is the "Instrument Cluster", and adapters pass the map on there. So an adapter is told that too. An iPhone on the cable
 * does without, and is told what it always was. The type is an idea of ppftt's: https://github.com/ppftt/carplay-test */
HERE static void labels(inside *p, u32 screen)
{
  u32 list = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), key = text(p, p->names[N_NAME]), uid = text(p, p->key_uid), kinds = text(p, p->key_kinds), cluster = text(p, p->cluster);
  number(p, screen, K_TYPE, MAP_STREAM);
  if (uid) word(p, screen, uid, p->id);
  if (list && key && kinds && cluster) { FN(f2, LIB(LIST_ADD))(list, cluster); FN(f3, LIB(DICT_SET))(screen, kinds, list); FN(f3, LIB(DICT_SET))(screen, key, cluster); }
  drop(p, cluster); drop(p, kinds); drop(p, uid); drop(p, key); drop(p, list);
}

/* This code stays in DiPO.exe when Lysview has gone, and CarPlay is then for the car's own page. An iPhone that is told of a second screen does not mind, but an
 * adapter for CarPlay without a cable took it for the first: that page got a picture of 640x384. So a phone is told only while there is somebody to take the
 * map. Lysview says when it goes. If it was ended by force it could not, and is just not heard of any more. */
HERE static int heard(inside *p)
{
  u32 last = p->on;
  return last && (int)(FN(u32 (*)(void), p->clock)() - last) < GONE_MS;      /* (int): it may be one ahead of the clock */
}

/* What one that connects says of itself in its first SETUP: which of our words are there, and the numbers that a few of them begin with, as those of its system and
 * its AirPlay. That is the same each time, and differs between an iPhone and an adapter in its place. Also whether its address on the wire was made from the
 * network card's number, as Linux does it and iOS does not. Not its name, nor anything else of its owner's */
HERE static u32 who_is(inside *p, u32 session, u32 request)
{
  const u8 *address = (const u8 *)(session + S_FAMILY + 8);      /* a sockaddr_in6, beginning with the network's kind */
  u32 sum = 0x811C9DC5u, has = 0;
  for (int i = 0; i < INSIDE_WORDS; i++) {
    u32 key = text(p, p->words[i]), n = 0;
    int e = 0;
    if (key && FN(f2, LIB(DICT_GET))(request, key)) {
      has |= 1u << i;
      if (i < INSIDE_NUMBERS) n = (u32)FN(g3, LIB(DICT_NUMBER))(request, key, (u32)&e);
    }
    drop(p, key);
    if (i < INSIDE_NUMBERS) { p->number[i] = e ? 0 : n; sum = (sum ^ p->number[i]) * 0x01000193u; }
  }
  p->has = has; p->from_mac = address[11] == 0xFF && address[12] == 0xFE;
  return (((sum ^ has) * 0x01000193u ^ p->from_mac) * 0x01000193u) | 1;
}

/* What /info says of the second screen has to fit what the answer to the first SETUP says of it. An iPhone that was told of the screen, but not that it may use it, asked
 * for no map and ended the session (in a car). Either can be asked for first: in the logs of a car it is SETUP, and /info follows within a tenth of a second.
 * So the first question of a connection decides for both. request: the first SETUP's; 0: it is /info that asks */
HERE static int offers(inside *p, u32 session, u32 request)
{
  u32 now = FN(u32 (*)(void), p->clock)(), by = request ? BY_SETUP : BY_INFO;
  if (request) p->who = who_is(p, session, request);
  if (p->decided && (request || (!(p->by & BY_INFO) && (int)(now - p->decided) < SAME_MS))) {      /* (int): as in heard() */
    p->by |= by;
    return (int)p->offered;
  }
  p->decided = now | 1; p->by = by; p->offered = (u32)heard(p); p->left_out = 0;
  for (int i = 0; p->who && i < INSIDE_KNOWN; i++) if (p->not_for[i] == p->who) p->left_out = 1;      /* /info does not say who asks. If it comes first, that is taken for the one that was there last */
  if (p->left_out) p->offered = 0;
  return (int)p->offered;
}

/* ---- two fingers, to zoom a map ----
 * The car names its touch screen in /info, in the list "hidDevices", with a description as the USB standard has them for such a thing; a finger is then sent as a
 * command, "hidSendReport", in the form that the description gives. The car's is for one finger. An iPhone takes two (in its maps from iOS 26 on) if the description
 * has two, and each report says of both. So the answer gets a new list, in which the car's touch screen has another description (TWO_INSTEAD), or in which there is one
 * more (TWO_BESIDE). The car's own list and what is in it are not changed: DiPO.exe may keep them.
 *
 * Descriptions and reports are data objects of the library's, and where it makes one is not known. So the car's own description is looked at: which of its words leads to
 * the bytes, which one says how many there are, and which one counts the references. A copy with our bytes is one of ours, and counts from so far up that the library
 * never comes to give it back. Each step is checked, and if one is not as expected the iPhone is told nothing new: `step` and `seen` say what was there. */
HERE static int can_read(inside *p, u32 at, u32 n) { return at >= 0x10000 && at < 0x80000000u - n && !FN(f2, p->does[DO_BAD])(at, n); }
HERE static int described(const volatile u8 *d, u32 n)  /* n bytes are whole items of a description, and all that was opened in it is closed */
{
  u32 i = 0;
  int open = 0, had = 0;
  while (i < n) {
    u32 item = d[i], size = item & 3;
    if (item == 0xFE) return 0;
    if ((item & 0xFC) == 0xA0) { open++; had = 1; }
    if ((item & 0xFC) == 0xC0 && --open < 0) return 0;
    i += 1 + (size == 3 ? 4 : size);
  }
  return i == n && had && !open;
}
HERE static int look_into(inside *p, two_seen *s)
{
  u32 from = s->object - 4 * TWO_FRONT;
  if (s->object & 3 || !can_read(p, from, 4 * TWO_WORDS)) return 0;
  for (u32 i = 0; i < TWO_WORDS; i++) s->words[i] = MEM(from + 4 * i);
  for (u32 j = 2 * TWO_FRONT; j < 2 * TWO_WORDS; j++) {      /* one of its words leads to the bytes, or they begin there, in the object itself */
    u32 i = j / 2, at = j & 1 ? from + 4 * i : s->words[i];
    const volatile u8 *d = (const volatile u8 *)at;
    if (!can_read(p, at, 4) || (d[0] != 0x05 && d[0] != 0x06)) continue;      /* each begins with the page of what follows */
    for (u32 k = TWO_FRONT; k < TWO_WORDS; k++) {
      u32 n = s->words[k];
      if (k == i || n < 16 || n > 1024 || !can_read(p, at, n) || !described(d, n)) continue;
      for (u32 b = 0; b < sizeof s->first; b++) s->first[b] = b < n ? d[b] : 0;
      s->at = at; s->bytes = n;
      return 1;
    }
  }
  return 0;
}
/* The word that goes up by the same each time that a list takes the object in, and is as before once the list has gone */
HERE static int counted(inside *p, const two_seen *s)
{
  u32 from = s->object - 4 * TWO_FRONT, list = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), was[4][TWO_WORDS], found = 0;
  if (!list) return 0;
  for (int k = 0; k < 4; k++) {
    for (u32 i = 0; i < TWO_WORDS; i++) was[k][i] = MEM(from + 4 * i);
    if (k < 3) FN(f2, LIB(LIST_ADD))(list, s->object);
  }
  drop(p, list);
  for (u32 i = 0; i < TWO_WORDS; i++) {
    u32 by = was[1][i] - was[0][i];
    if (!by || by > 0x10000 || was[2][i] - was[1][i] != by || was[3][i] - was[2][i] != by || MEM(from + 4 * i) != was[0][i]) continue;
    found++; p->count_at = i; p->count_by = by;
  }
  return found == 1;
}
HERE static u32 made(inside *p, u32 *to, const two_seen *s, u8 *ours, u32 n)      /* an object as the car's, with n bytes of ours */
{
  u32 in = s->at - (s->object - 4 * TWO_FRONT);
  volatile u8 *bytes = in < 4 * TWO_WORDS ? (u8 *)to + in : ours;
  for (u32 i = 0; i < TWO_WORDS; i++) {
    u32 w = s->words[i];
    to[i] = i == p->count_at ? w + (p->count_by << 12) : i < TWO_FRONT ? w : w == s->at ? (u32)bytes : w == s->bytes ? n : w;
  }
  p->bytes_in = bytes == ours ? 0 : in;
  if (p->bytes_in) for (u32 b = 0; b < n; b++) bytes[b] = ours[b];
  return (u32)(to + TWO_FRONT);
}
HERE static u32 value(inside *p, u32 dict, u32 key)     /* of any kind, as the library's object */
{
  if (p->gets) return FN(f2, LIB(DICT_GET))(dict, key);
  for (u32 type = 0; type < 64; type++) {              /* it has only said whether there is one: then by its kind, and which number that has is not known */
    int e = 0;
    u32 v = FN(f4, LIB(DICT_TYPED))(dict, key, type, (u32)&e);
    if (v && !e) return v;
  }
  return 0;
}
HERE static u32 device(inside *p, u32 devices, u32 i)
{
  int e = 0;
  u32 d = FN(f4, LIB(LIST_TYPED))(devices, i, FN(u32 (*)(void), LIB(DICT_TYPE))(), (u32)&e);
  return e ? 0 : d;
}
HERE static int offer_two(inside *p, u32 way, u32 answer, u32 devices, u32 n, u32 touch, const u32 *k)
{
  const two_seen *s = &p->seen[touch];
  u32 car = device(p, devices, touch), own = way == TWO_BESIDE ? text(p, p->names[N_OWN]) : 0, id = way == TWO_BESIDE ? own : value(p, car, LIB(K_UUID));
  u32 list = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), keep = FN(f3, LIB(LIST_NEW))(0, 0, LIB(LIST_VALUES)), d = dictionary(p);
  int ok = id && list && keep && d;
  for (u32 i = 0; ok && i < n; i++) ok = device(p, devices, i) != 0;
  if (ok && !p->sender) ok = (p->sender = FN(f6, p->does[DO_THREAD])(0, 32768, p->sender_at, (u32)p, 0, 0)) != 0;
  if (ok) {
    for (u32 i = 0; i < TWO_THINGS; i++) made(p, p->thing[i], s, p->sent[i], TWO_REPORT);
    FN(f3, LIB(DICT_SET))(d, LIB(K_UUID), id);
    FN(f3, LIB(DICT_SET))(d, k[N_DESCRIPTOR], made(p, p->desc_thing, s, p->desc, p->desc_bytes));
    for (int i = N_NAME; i <= N_COUNTRY; i++) { u32 v = value(p, car, k[i]); if (v) FN(f3, LIB(DICT_SET))(d, k[i], v); }
    for (u32 i = 0; i < n; i++) {
      if (i == touch) FN(f2, LIB(LIST_ADD))(list, d);
      if (i != touch || way == TWO_BESIDE) FN(f2, LIB(LIST_ADD))(list, device(p, devices, i));
    }
    FN(f2, LIB(LIST_ADD))(keep, id);
    p->name = id;
    u32 before = p->hold[p->holds & 1];                /* the thread may still have the last one's in its hand, but not the one's before that */
    p->hold[p->holds++ & 1] = keep; keep = before;
    FN(f3, LIB(DICT_SET))(answer, k[N_DEVICES], list);
  }
  drop(p, own); drop(p, d); drop(p, keep); drop(p, list);
  return ok;
}
/* In a car both ways did for an iPhone on the cable, the first one better, and an adapter in its place took only the second. So the first is only for one that has just said, in the SETUP before
 * this /info, what no adapter says. The words' numbers are those of map.c: the second one is iOS's, which adapters leave out */
HERE static u32 way_for(inside *p)
{
  int asked = p->decided && p->by == BY_SETUP && (int)(FN(u32 (*)(void), p->clock)() - p->decided) < SAME_MS;      /* (int): as in heard() */
  p->why = !asked ? FOR_UNKNOWN : p->from_mac || p->left_out || !p->number[1] ? FOR_ADAPTER : p->number[1] < IOS_TWO ? FOR_OLDER : FOR_IPHONE;
  return p->why == FOR_IPHONE ? TWO_INSTEAD : TWO_BESIDE;
}
HERE static u32 two_fingers(inside *p, u32 way, u32 answer)      /* gives how far it came */
{
  u32 k[NAMES], step = AT_LIST, touch = TWO_DEVICES, n = 0, devices;
  int e = 0;
  for (int i = 0; i < NAMES; i++) k[i] = text(p, p->names[i]);
  for (u32 i = 0; i < TWO_DEVICES; i++) p->seen[i].object = p->seen[i].bytes = 0;
  devices = FN(f4, LIB(DICT_TYPED))(answer, k[N_DEVICES], FN(u32 (*)(void), LIB(LIST_TYPE))(), (u32)&e);
  if (devices && !e) {
    step = AT_SCREEN;
    p->gets = FN(f2, LIB(DICT_GET))(answer, k[N_DEVICES]) == devices;
    n = FN(f1, LIB(LIST_COUNT))(devices);
    for (u32 i = 0; i < n && i < TWO_DEVICES; i++) {
      two_seen *s = &p->seen[i];
      u32 d = device(p, devices, i);
      s->object = d ? value(p, d, k[N_DESCRIPTOR]) : 0;
      if (s->object && look_into(p, s) && touch == TWO_DEVICES && s->first[0] == 0x05 && s->first[1] == 0x0D && s->first[2] == 0x09 && s->first[3] == 0x04) touch = i;      /* "touch screen" */
    }
  }
  p->devices = n;
  if (touch < TWO_DEVICES) step = !counted(p, &p->seen[touch]) ? AT_COUNT : offer_two(p, way, answer, devices, n, touch, k) ? TWO_DONE : AT_OFFER;
  for (int i = 0; i < NAMES; i++) drop(p, k[i]);
  return step;
}

HERE static int there_still(inside *p)                  /* the one that was told of two is connected: its session is not to be used any more after that */
{
  return p->told_two && p->newest && MEM(p->state) == 4 && can_read(p, p->newest + S_SETUP, 4) && MEM(p->newest + S_SETUP) == (u32)p->thunk[HOOK_SETUP];
}
HERE static void send_two(inside *p, const volatile u8 *r)
{
  u32 i = p->sends % TWO_THINGS, d = dictionary(p), kind = text(p, p->names[N_SEND]), key = text(p, p->names[N_REPORT]);
  volatile u8 *to = p->bytes_in ? (u8 *)p->thing[i] + p->bytes_in : p->sent[i];
  if (d && kind && key) {
    for (int b = 0; b < TWO_REPORT; b++) to[b] = r[b];
    FN(f3, LIB(DICT_SET))(d, LIB(K_TYPE), kind); FN(f3, LIB(DICT_SET))(d, LIB(K_UUID), p->name); FN(f3, LIB(DICT_SET))(d, key, (u32)(p->thing[i] + TWO_FRONT));
    u32 e = FN(f4, LIB(SEND_COMMAND))(p->newest, d, 0, 0);
    if (e) { p->send_errors++; p->send_error = e; }
    p->sends++;
  }
  drop(p, key); drop(p, kind); drop(p, d);
}
/* A thread, one for as long as DiPO.exe runs: sends what the app has put there. If it is behind, of moves only the last one counts; that a finger comes or goes is never left out */
HERE u32 inside_sender(inside *p)
{
  u32 idle = 0;
  for (;;) {
    u32 put = p->put_two;
    if (put == p->taken_two) idle++; else idle = 0;
    FN(f1, p->does[DO_SLEEP])(!p->told_two ? 200 : idle > 250 ? 16 : 4);
    if (put - p->taken_two > TWO_THINGS) p->taken_two = put - TWO_THINGS;
    for (; p->taken_two != put; p->taken_two++) {
      const volatile u8 *r = p->report[p->taken_two % TWO_THINGS], *next = p->report[(p->taken_two + 1) % TWO_THINGS];
      if (!there_still(p)) { p->taken_two = put; break; }
      if (put - p->taken_two > 4 && r[1] == next[1] && r[7] == next[7]) p->skipped++; else send_two(p, r);
    }
  }
}

/* copyProperty(server, name, qualifier, error, ours): asked for "vehicleInformation", the last thing for /info. The answer so far is in the
 * caller's caller's r5, which the function between has kept at its stack's start. */
HERE u32 inside_on_info(inside *p, u32 *r)
{
  u32 go_on = LIB(0x74540), *kept = r + 13 + 0x58 / 4;
  if (r[1] != LIB(K_VEHICLE) || kept[8] != LIB(0x7594)) return go_on;
  u32 way = kept[1] && heard(p) ? way_for(p) : 0;      /* only while the app is there, as with the map: nobody else sends for two. Before offers(), which takes note of this /info */
  u32 label = way && (p->why == FOR_ADAPTER || p->why == FOR_UNKNOWN);
  p->told_two = 0;
  if (way && p->two) { p->step = two_fingers(p, way, kept[1]); p->told_two = p->step == TWO_DONE ? way : 0; p->tried++; }
  if (!offers(p, 0, 0)) return go_on;
  u32 answer = kept[1], screens = a_list(p, answer, K_DISPLAYS), d = screens ? dictionary(p) : 0;
  if (!d) { p->error = 1; return go_on; }
  number(p, d, K_FEATURES, 0); number(p, d, K_FPS, p->fps);
  number(p, d, K_WIDTH, p->width); number(p, d, K_HEIGHT, p->height); number(p, d, K_WIDE, p->wide_mm); number(p, d, K_HIGH, p->high_mm);
  word(p, d, LIB(K_UUID), p->id);
  u32 key = text(p, p->key_url);
  if (key) word(p, d, key, p->url);
  drop(p, key);
  if (label) labels(p, d);
  p->labelled = label;
  if (areas(p, d)) FN(f2, LIB(LIST_ADD))(screens, d); else p->error = 1;
  drop(p, d);
  features(p, answer, LIB(K_EXTENDED));
  p->infos++;
  return go_on;
}

HERE u32 inside_on_session(inside *p, u32 *r)           /* sessionCreated(server, session, ours): the library's client fills in the session's functions */
{
  FN(f4, LIB(0x7956C))(r[0], r[1], r[2], r[3]);
  if (MEM(r[1] + S_SETUP) == LIB(0x74E2C)) MEM(r[1] + S_SETUP) = (u32)p->thunk[HOOK_SETUP]; else p->error = 2;
  p->sessions++;
  if (p->by != BY_INFO || (int)(FN(u32 (*)(void), p->clock)() - p->decided) >= SAME_MS) p->decided = p->by = p->offered = p->told_two = 0;      /* a new connection, unless its /info has just come before it */
  p->newest = 0;
  p->port = 0;                                         /* a stream that is still waited for is of a phone before this one: a pulled cable does not end it */
  return 0;
}

HERE static int all(inside *p, u8 *to, u32 n)
{
  while (n) {
    int k = (int)FN(f4, p->does[DO_RECV])(p->conn, (u32)to, n, 0);
    if (k <= 0) return 0;
    to += k; n -= (u32)k;
  }
  return 1;
}
HERE static void into_ring(inside *p, u32 at, const u8 *from, u32 n)      /* n: a multiple of 4 */
{
  for (u32 i = 0; i < n; i += 4) *(volatile u32 *)(p->ring + ((at + i) & (INSIDE_RING - 1))) = *(const u32 *)(const void *)(from + i);
}

HERE static int more(inside *p)                         /* waits for the next one, and asks for a whole picture meanwhile when that is wanted, as dipo_command_force_keyframe does */
{
  for (;;) {
    u32 set[2] = { 1, p->conn }, time[2] = { 0, 200000 };
    if (p->key_wanted) {
      u32 d = dictionary(p), params = dictionary(p);   /* which screen is meant is said in "params": beside the type it is not read, and the iPhone sends one of the middle screen */
      p->key_wanted = 0;
      if (d && params) {
        FN(f3, LIB(DICT_SET))(d, LIB(K_TYPE), LIB(K_FORCE_KEY)); word(p, params, LIB(K_UUID), p->id);
        FN(f3, LIB(DICT_SET))(d, LIB(K_PARAMS), params);
        FN(f4, LIB(SEND_COMMAND))(p->session, d, 0, 0);
      }
      drop(p, params); drop(p, d);
    }
    if (FN(f5, p->does[DO_SELECT])(0, (u32)set, 0, 0, (u32)time)) return all(p, p->head, 128);
  }
}

/* what the map is to look like, once more now that it is there: an iPhone may leave out the layout in the first address (mib2q-carplay-rgi does the same) */
HERE static void show(inside *p)
{
  u32 d = dictionary(p), params = dictionary(p);
  if (d && params) {
    word(p, d, LIB(K_TYPE), p->show); word(p, params, LIB(K_UUID), p->id); word(p, params, LIB(K_URL), p->url);
    FN(f3, LIB(DICT_SET))(d, LIB(K_PARAMS), params);
    FN(f4, LIB(SEND_COMMAND))(p->session, d, 0, 0);
  }
  drop(p, params); drop(p, d);
}

/* the stream: 128 bytes with the length, the kind at 4, then the data. Only pictures are encrypted. */
HERE u32 inside_reader(inside *p)
{
  u32 no = 0, shown = 0;
  FN(f3, p->does[DO_IOCTL])(p->listener, FIONBIO, (u32)&no);      /* the library makes it one that does not wait */
  p->conn = FN(f3, p->does[DO_ACCEPT])(p->listener, 0, 0);
  FN(f1, p->does[DO_CLOSESOCKET])(p->listener);
  p->listener = (u32)NO_SOCKET;
  if (p->conn == (u32)NO_SOCKET) return 0;             /* it never came, so it has not ended either */
  FN(f3, p->does[DO_IOCTL])(p->conn, FIONBIO, (u32)&no);
  p->start = p->put;
  p->came++;
  while (more(p)) {
    u32 n = *(u32 *)(void *)p->head, kind = p->head[4], head[2];
    if (n > INSIDE_ROOM - 4 || !all(p, p->room, n)) break;
    if (kind == OP_PICTURE && p->sealed == 2) {        /* ChaCha20-Poly1305: a number for each picture, the 128 bytes are signed too, 16 bytes of signature behind */
      int e = 0;
      if (n < 16) break;
      n -= 16;
      FN(f3, LIB(CHACHA_BEGIN))((u32)p->chacha, (u32)p->key, (u32)p->nonce);
      FN(f3, LIB(CHACHA_ALSO))((u32)p->chacha, (u32)p->head, 128);
      u32 done = FN(f4, LIB(CHACHA_RUN))((u32)p->chacha, (u32)p->room, n, (u32)p->room);
      done += FN(f4, LIB(CHACHA_END))((u32)p->chacha, (u32)p->room + done, (u32)p->room + n, (u32)&e);
      if (e || done != n) { p->bad++; p->error = 0x100; break; }
      for (int i = 0; i < 8 && !++p->nonce[i]; i++) ;
    } else if (kind == OP_PICTURE && p->sealed == 1 && FN(f4, LIB(AES_RUN))((u32)p->aes, (u32)p->room, n, (u32)p->room)) { p->bad++; break; }
    if (kind == OP_SETTINGS && n <= INSIDE_SETTINGS) {
      p->settings_bytes = 0;
      for (u32 i = 0; i < n; i++) p->settings[i] = p->room[i];
      __sync_synchronize();
      p->settings_bytes = n;
    }
    if (kind == OP_PICTURE && !shown++) show(p);
    if (kind == OP_PICTURE || kind == OP_SETTINGS) {
      u32 at = p->put, whole = (n + 3) & ~3u;
      head[0] = n; head[1] = kind;
      into_ring(p, at, (const u8 *)head, 8); into_ring(p, at + 8, p->room, whole);
      __sync_synchronize();
      p->put = at + 8 + whole;
    }
  }
  FN(f1, p->does[DO_CLOSESOCKET])(p->conn);
  p->conn = (u32)NO_SOCKET;
  p->ended++;
  return 0;
}

HERE static int still_reading(inside *p)               /* the reader before this one: its sockets are closed, so it ends */
{
  if (!p->thread) return 0;
  if (p->listener != (u32)NO_SOCKET) FN(f1, p->does[DO_CLOSESOCKET])(p->listener);
  if (p->conn != (u32)NO_SOCKET) FN(f1, p->does[DO_CLOSESOCKET])(p->conn);
  if (FN(f2, p->does[DO_WAIT])(p->thread, 2000)) return 1;
  FN(f1, p->does[DO_CLOSE])(p->thread);
  p->thread = 0;
  return 0;
}

HERE static u32 open_stream(inside *p, u32 session, u32 stream)      /* gives 0, or where it failed */
{
  int e = 0;
  u32 port = 0;
  u64 id = FN(g3, LIB(DICT_NUMBER))(stream, LIB(K_ID), (u32)&e);
  if (e || !id) return 3;
  if (still_reading(p)) return 4;
  if (p->sealed == 1) FN(f1, LIB(AES_END))((u32)p->aes);
  p->sealed = 0;
  if (MEM(session + S_PAIRED)) {
    for (int i = 0; i < 8; i++) p->nonce[i] = 0;
    if (FN(f7, LIB(KEY_NEW))(session, (u32)id, (u32)(id >> 32), 0, 0, 32, (u32)p->key)) return 5;
    p->sealed = 2;
  } else {
    FN(f6, LIB(KEY_OLD))(session + S_KEY, 16, (u32)id, (u32)(id >> 32), (u32)p->key, (u32)p->iv);
    if (FN(f3, LIB(AES_BEGIN))((u32)p->aes, (u32)p->key, (u32)p->iv)) return 6;
    p->sealed = 1;
  }
  p->conn = p->listener = (u32)NO_SOCKET;
  p->session = session;
  if (FN(f7, LIB(LISTEN))(*(volatile u16 *)(session + S_FAMILY), 1, 6, 0, (u32)&port, (u32)(-176 * 1024), (u32)&p->listener)) return 7;
  p->thread = FN(f6, p->does[DO_THREAD])(0, 32768, p->reader, (u32)p, 0, 0);
  if (!p->thread) { FN(f1, p->does[DO_CLOSESOCKET])(p->listener); p->listener = (u32)NO_SOCKET; return 8; }
  p->port = port;
  return 0;
}

/* The function called before a SETUP is answered: the request is in the caller's r9. The answer is where its own caller wants it: a pointer to
 * that place was its third argument, sp + 0x10 there. */
HERE u32 inside_on_setup(inside *p, u32 *r)
{
  u32 go_on = LIB(0x74E2C), *kept = r + 13 + 0x8C / 4, *above = kept + 9;
  if (r[12] != LIB(0x1622C) || kept[8] != LIB(0x8080)) { p->error = 9; return go_on; }
  u32 request = r[9], answer = above[0x10 / 4], streams = a_list(p, request, K_STREAMS);
  p->setups++; p->newest = r[0];
  if (!answer || !request || !(streams ? p->offered : (u32)offers(p, r[0], request))) return go_on;      /* one that was told is answered, whether Lysview is still there or not */
  if (!streams) {
    u32 key = text(p, p->key_features);
    features(p, answer, key);
    drop(p, key);
    return go_on;
  }
  u32 n = FN(f1, LIB(LIST_COUNT))(streams);
  for (u32 i = 0; i < n; i++) {
    int e = 0;
    u32 stream = FN(f4, LIB(LIST_TYPED))(streams, i, FN(u32 (*)(void), LIB(DICT_TYPE))(), (u32)&e);
    if (e || !stream || (u32)FN(g3, LIB(DICT_NUMBER))(stream, LIB(K_TYPE), (u32)&e) != MAP_STREAM) continue;
    p->asked++;
    u32 bad = open_stream(p, r[0], stream);
    if (bad) { p->error = bad; continue; }
    u32 d = dictionary(p);
    if (!d) continue;
    number(p, d, K_TYPE, MAP_STREAM); number(p, d, K_PORT, p->port);
    FN(f2, LIB(ADD_STREAM))(answer, d);
    drop(p, d);
  }
  return go_on;
}

HOOK(inside_info, inside_on_info)
HOOK(inside_session, inside_on_session)
HOOK(inside_setup, inside_on_setup)
