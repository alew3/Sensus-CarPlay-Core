/* map.c - the iPhone's own map for the driver display (DIM): puts inside.c into the unit's DiPO.exe, takes from there what the iPhone sends for a
 * second screen, and gives it to a decoder of its own (map_video.c). display.c draws what comes out. See inside.c for how the iPhone is asked.
 * From Lysview 2.0 by Zephyre195. Changed for this core: 60 pictures a second can be asked for, the middle screen keeps its own 60, and the map is
 * turned off when the middle screen falls behind beside it (dim_watch).
 *
 * Everything runs on carplay.c's thread and is in memory only: when the unit restarts, it is as it was. The code stays in DiPO.exe when the app ends,
 * as the iPhone is connected with it, but asks no other for a map (map_leave); the next start finds it there. Before anything is written, the places of DipoClient.dll
 * that it depends on are compared with those of an IHU 3.2. If the iPhone cannot connect with it three times, or the unit went
 * down twice right after it had connected, it is turned off by itself. An adapter that takes the second screen for the first is told of one screen (map_middle).
 * Nothing of this runs before dim_map() is called. */
#include "internal.h"
#include "h264.h"
#include "inside.h"

volatile int dim_state, dim_rate;                      /* DIM_..., and what was chosen last */
static volatile int on, changed;                       /* from the page */
static int stream_now(void);
static int strikes, slow;                              /* see dim_watch */
static int look_back;                                  /* the map was on at the last start, see display_left */
enum { MAP_W = 640, MAP_H = 384 };                     /* the rows of the driver display that can be seen, in whole blocks of 16 */
/* What can be seen of it between the gauges, measured on a photo of the test colours: 463 of the 640 dots at the narrowest place, in the middle. An
 * iPhone puts the turn card at the side from 660 * 0.153 mm / (115 mm / 640) = 562 dots on, and above the map only if 0.3 of the height is more than
 * 115 * 0.153 / (115 / 640) = 98 dots, so at least 327. */
enum { SAFE_X = 96, SAFE_Y = 16, SAFE_W = 448, SAFE_H = 352 };
enum { UI_AT = 0x730E8, CLIENT_AT = 0xA2838 };      /* dipo_command_request_ui in the library; -> the library's client */
enum { SERVER_COPY = 0x1C, SERVER_SESSION = 0x24, COPY_AT = 0x74540, SESSION_AT = 0x7956C };      /* the server's two pointers, and to what they point */

/* what is relied on: { place, words }, without the addresses in between, which differ with where the library is */
static const struct { u32 at, words; } CODE[] = {
  { 0x10D4, 5 }, { 0x16F4, 13 }, { 0x6B38, 5 }, { 0x7570, 17 }, { 0x8070, 6 }, { 0x15C8C, 5 }, { 0x15E88, 26 }, { 0x1604C, 8 }, { 0x161DC, 20 }, { 0x74540, 6 }, { 0x74E2C, 4 }, { 0x7956C, 8 }, { 0x79684, 12 }, { 0x994C, 3 },
  { 0x1CA60, 9 }, { 0x1CAD4, 8 }, { 0x1CAF8, 1 }, { 0x1CA5C, 1 }, { 0x26160, 9 }, { 0x26118, 10 }, { 0x2762C, 12 }, { 0x1C6D0, 9 }, { 0x1C768, 1 }, { 0x1C720, 9 }, { 0x1C614, 1 }, { 0x25D54, 11 }, { 0x1CCA4, 11 }, { 0x1C5E4, 1 },
  { 0xBEF0, 4 }, { 0x543E4, 6 }, { 0x18580, 6 }, { 0xC248, 14 }, { 0x2ADD0, 9 }, { 0x2A864, 8 }, { 0x2AA70, 11 }, { 0x2C264, 3 }, { 0x2C878, 9 }, { 0x2C920, 8 }, { 0x2CAF0, 6 }, { 0xE470, 6 }, { 0x13204, 58 }, { 0x16BA8, 59 },
};
#define CODE_SUM 0x9962823Bu
/* topAligned: the turn card is above the map. Without it an iPhone puts the card in a column at the side while it navigates, and moves the
 * middle of the map away from that (0.10.1, in a car); it keeps room for the column even where no card is shown. */
static const char URL[] = "maps:/car/instrumentcluster?showETA=yes&maneuverLayout=topAligned";      /* the map with the next turn */

/* what one that connects may say of itself, see who_is() in inside.c. Of the first three their number counts too */
static const char *const WORDS[INSIDE_WORDS] = { "sourceVersion", "osVersion", "osBuildVersion", "model", "name", "osName", "deviceID", "macAddress", "sessionUUID", "timingPort", "timingProtocol", "timingPeerInfo",
  "ekey", "eiv", "et", "features", "extendedFeatures", "enabledFeatures", "supportedFeatures", "groupUUID", "sessionCorrelationUUID", "statsCollectionEnabled", "keepAliveLowPower", "isScreenMirroringSession" };

static u32 there, lib, tried;                          /* where our memory is in DiPO.exe, and its library; when it was last looked for */
static struct { u32 infos, sessions, setups, asked, came, ended, bad, port, error, sealed; } is, was;
#define AT(what) (there + (u32)__builtin_offsetof(inside, what))
typedef char counters_check[__builtin_offsetof(inside, sealed) - __builtin_offsetof(inside, infos) + 4 == sizeof is ? 1 : -1];

static int known(void)
{
  u32 sum = 0x811C9DC5u, w[64];
  for (u32 i = 0; i < sizeof CODE / sizeof *CODE; i++) {
    if (!dipo_peek(lib + CODE[i].at, w, CODE[i].words * 4)) { LOGE("[map] the library cannot be read at %x", CODE[i].at); return 0; }
    for (u32 k = 0; k < CODE[i].words; k++) sum = (sum ^ w[k]) * 0x01000193u;
  }
  if (sum != CODE_SUM) LOGE("[map] this DipoClient.dll is another one: %x. Nothing is changed", sum);
  return sum == CODE_SUM;
}

static int unseen;                                     /* the phone that is connected came while the server had the library's own pointers, or an older version's: nothing is known of it */
/* Does this pointer lead to what another version of this file has put there? The app was updated, and the unit has not restarted since. */
static int older(u32 hook)
{
  u32 thunk[4] = { 0 }, magic = 0;
  return dipo_peek(hook, thunk, 16) && thunk[0] == 0xE59FC000 && dipo_peek(thunk[2], &magic, 4) && magic >> 8 == INSIDE_MAGIC >> 8;
}

/* The unit ends its CarPlay library when the iPhone is unplugged and sets it up again for the next one, with a new server that has the library's
 * own pointers: they are changed again each time. An adapter that stays plugged in keeps its server, and with it an older version's pointers, so those
 * are changed too. 1: they lead to us; 0: there is no server now, or it is not ready */
static int attach(void)
{
  static const u32 none = 0;
  u32 client = 0, server = 0, hook[3] = { 0 }, copy = AT(thunk[HOOK_INFO]), session = AT(thunk[HOOK_SESSION]);
  if (!dipo_peek(lib + CLIENT_AT, &client, 4) || !client || !dipo_peek(client, &server, 4) || !server || !dipo_peek(server + SERVER_COPY, hook, 12)) return 0;
  if (hook[0] == copy && hook[2] == session) return 1;
  if (older(hook[0])) hook[0] = copy;
  if (older(hook[2])) hook[2] = session;
  if ((hook[0] != lib + COPY_AT && hook[0] != copy) || (hook[2] != lib + SESSION_AT && hook[2] != session)) return 0;
  if (!dipo_poke(AT(key_wanted), &none, 4) || !dipo_poke(server + SERVER_SESSION, &session, 4) || !dipo_poke(server + SERVER_COPY, &copy, 4)) return 0;
  unseen = 1;
  LOG("[map] in place, in the server at %x", server);
  return 1;
}

static int two_wants(void);                            /* what the next one is to be told of fingers */
static int install(void)                               /* 1: it is there; 0: not yet; below 0: DIM_... */
{
  u32 client = 0, server = 0, hook[3] = { 0 }, ui = 0;
  if (!dipo_ui || !dipo_peek(dipo_ui, &ui, 4) || !(lib = ui - UI_AT) || lib & 0xFFF) return DIM_OTHER;
  if (!dipo_peek(lib + CLIENT_AT, &client, 4) || !client || !dipo_peek(client, &server, 4) || !server) return 0;
  if (!dipo_peek(server + SERVER_COPY, hook, 12) || !hook[0] || !hook[2]) return 0;
  if (!known()) return DIM_OTHER;
  if (hook[0] != lib + COPY_AT) {                      /* an earlier start has been here */
    u32 thunk[4] = { 0 }, head[3] = { 0 };
    if (!dipo_peek(hook[0], thunk, 16) || !dipo_peek(thunk[2], head, 12)) return DIM_OTHER;
    if (thunk[0] == 0xE59FC000 && head[0] == INSIDE_MAGIC && head[2] == lib) { there = thunk[2]; LOG("[map] it is in DiPO.exe already, at %x", there); return 1; }
    if (thunk[0] != 0xE59FC000 || head[0] >> 8 != INSIDE_MAGIC >> 8) { LOGE("[map] another program is there already"); return DIM_OTHER; }
    LOG("[map] an older one is in DiPO.exe, it is replaced");      /* its memory is left alone: the iPhone may be using it */
  } else {                                             /* the iPhone was unplugged after an earlier start had ended: nothing leads to our memory any more, but it is still there */
    u32 was_at = noted(L"map-at", 0), head[3] = { 0 };
    if (was_at && dipo_peek(was_at, head, 12) && head[0] == INSIDE_MAGIC && head[2] == lib) { there = was_at; LOG("[map] it is in DiPO.exe still, at %x", there); return 1; }
  }
  HANDLE core = dll_load("coredll.dll"), ws = dll_load("ws2.dll"), dipo = dipo_process();
  void *(*get)(HANDLE, void *, DWORD, DWORD, DWORD) = dll_function(core, "VirtualAllocEx");
  BOOL (*flush)(HANDLE, const void *, DWORD) = dll_function(core, "FlushInstructionCache");
  static const char *const DOES_NAME[DOES] = { "CreateThread", "WaitForSingleObject", "CloseHandle", "IsBadReadPtr", "Sleep", "accept", "recv", "closesocket", "ioctlsocket", "select" };
  void (*const HOOK[HOOKS])(void) = { inside_info, inside_session, inside_setup };
  u32 from = (u32)inside_begin & ~1u;                  /* a function's address has the lowest bit set: Thumb */
  u32 code = ((u32)inside_end & ~1u) - from, data = (sizeof(inside) + 15) & ~15u, front = (data + code + 4095) & ~4095u, all = front + INSIDE_ROOM + INSIDE_RING;
  u8 *mine = ihu_alloc(front), *back = ihu_alloc(front);
  inside *p = (inside *)(void *)mine;
  if (!get || !flush || !mine || !back) return DIM_CLOSED;
  for (int i = 0; i < DOES; i++) if (!(p->does[i] = (u32)dll_function(i < DO_ACCEPT ? core : ws, DOES_NAME[i])) && i != DO_BAD && i != DO_SLEEP) return DIM_CLOSED;      /* the map needs no Sleep: see two_beat() */
  if (!(p->clock = (u32)dll_function(core, "GetTickCount"))) return DIM_CLOSED;
  u32 at = (u32)get(dipo, 0, all, 0x3000, 0x40);       /* MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE */
  if (!at) { LOGE("[map] no memory in DiPO.exe, error %u", GetLastError()); return DIM_CLOSED; }
  p->magic = INSIDE_MAGIC; p->bytes = all; p->lib = lib;
  p->room = (u8 *)(at + front); p->ring = p->room + INSIDE_ROOM;
  p->reader = at + data + ((u32)inside_reader - from);
  for (int i = 0; i < HOOKS; i++) {
    p->thunk[i][0] = 0xE59FC000; p->thunk[i][1] = 0xE59FF000; p->thunk[i][2] = at;
    p->thunk[i][3] = at + data + ((u32)HOOK[i] - from);
  }
  p->width = MAP_W; p->height = MAP_H; p->wide_mm = 115; p->high_mm = 69; p->fps = (u32)dim_rate;      /* as many dots in a millimetre as on the middle screen */
  p->safe[0] = SAFE_X; p->safe[1] = SAFE_Y; p->safe[2] = SAFE_W; p->safe[3] = SAFE_H;
  p->listener = p->conn = ~0u;
  static const char *const NAME[NAMES] = { "hidDevices", "hidDescriptor", "name", "displayUUID", "hidProductID", "hidVendorID", "hidCountryCode", "hidSendReport", "hidReport", "5056b900" };
  for (int i = 0; i < NAMES; i++) fmt(p->names[i], sizeof p->names[i], "%s", NAME[i]);
  p->state = dipo_session; p->sender_at = at + data + ((u32)inside_sender - from);
  p->desc_bytes = (u32)two_describe(p->desc, FULL_W, FULL_H); p->two = p->does[DO_BAD] && p->does[DO_SLEEP] ? (u32)two_wants() : 0;
  fmt(p->key_url, sizeof p->key_url, "initialURL"); fmt(p->key_features, sizeof p->key_features, "enabledFeatures"); fmt(p->alt, sizeof p->alt, "altScreen");
  fmt(p->areas, sizeof p->areas, "viewAreas"); fmt(p->key_first, sizeof p->key_first, "initialViewArea"); fmt(p->key_safe, sizeof p->key_safe, "safeArea");
  fmt(p->key_x, sizeof p->key_x, "originXPixels"); fmt(p->key_y, sizeof p->key_y, "originYPixels"); fmt(p->show, sizeof p->show, "showUI");
  fmt(p->id, sizeof p->id, "b8000000-5056-4d41-8000-0000000000b8");
  fmt(p->key_uid, sizeof p->key_uid, "uid"); fmt(p->key_kinds, sizeof p->key_kinds, "properties"); fmt(p->cluster, sizeof p->cluster, "Instrument Cluster");
  fmt(p->url, sizeof p->url, "%s", URL);
  for (int i = 0; i < INSIDE_WORDS; i++) fmt(p->words[i], sizeof p->words[i], "%s", WORDS[i]);
  memcpy(mine + data, (const void *)from, code);
  LOG("[map] going into DiPO.exe: %u bytes of code, all of it %u KB at %x; the library at %x", code, all >> 10, at, lib);
  if (!dipo_poke(at, mine, front) || !dipo_peek(at, back, front) || memcmp(mine, back, front)) { LOGE("[map] it did not arrive whole"); return DIM_CLOSED; }
  flush(dipo, (void *)at, front);
  ihu_free(mine); ihu_free(back);
  there = at; noted(L"map-at", at);
  attach();
  return 1;
}

/* ---- the stream ---- */
static u8 *record;
static u32 at, frames;
static int need_key, running, over;                   /* need_key: only a whole picture helps; over: and none will come before the next connection */
static int wants_key, asks, asks_all, no_asking;       /* wants_key: one has to be asked for; asks: how often it was, without an answer; no_asking: that did harm */
static u32 asked_at, began_at, keys_then;
enum { MOST_ASKS = 3, MOST_ASKS_ALL = 10, ASK_EVERY = 2000 };
static h264_sps shape;

/* An iPhone sends one whole picture of the map by itself, the first, so no picture may be left out: they wait in the ring. If that one is gone, it is
 * asked for another (key_wanted in inside.c). Lysview 2.0 asked in a way that gave one of the middle screen instead, 965 times in a car, and CarPlay's
 * picture ended with that. So it is asked a few times only, and never again once it answers with the middle screen or CarPlay ends. */
static void broken(const char *why) { if (!wants_key && !over) LOG("[map] %s: a whole one is needed", why); need_key = wants_key = 1; }
static void asked_enough(const char *why)
{
  LOGE("[map] %s: no map before the iPhone's next connection", why);
  over = 1; wants_key = 0;
  map_asking(0);
}
static void ask_for_key(u32 now, int session)
{
  static const u32 yes = 1;
  static int live_was;
  int live = carplay_live, ended = live_was == LIVE_YES && live != LIVE_YES;
  live_was = live;
  if (!wants_key || !stream_now() || over || slow > 1) return;
  if (asks && ended) { no_asking = 1; asked_enough("CarPlay's picture ended after it was asked for"); return; }
  if (asks && now - asked_at >= ASK_EVERY - 500 && live == LIVE_YES && carplay_keys() != keys_then) { no_asking = 1; asked_enough("the iPhone sent a picture of the middle screen instead"); return; }
  if (asks && now - asked_at < ASK_EVERY) return;
  if (no_asking || asks >= MOST_ASKS || asks_all >= MOST_ASKS_ALL) { asked_enough(no_asking ? "asking did harm before" : "no whole picture came"); return; }
  if (session != 4 || live == LIVE_ASKED || now - began_at < 1000) return;      /* not while anything connects */
  keys_then = carplay_keys(); asked_at = now; asks++; asks_all++;
  map_asking(1);
  LOG("[map] the iPhone is asked for a whole picture, time %d", asks);
  if (!dipo_poke(AT(key_wanted), &yes, 4)) asked_enough("it cannot be asked");
}

static void settings(const u8 *a, u32 n, u32 now)      /* an "avcC" record: the stream's settings, each with its length in two bytes */
{
  static u8 o[INSIDE_SETTINGS + 64];
  u32 m = 0, k = 6;
  h264_sps s;
  char h[120];
  int good = 0;
  LOG("[map] settings, %u bytes: %s", n, hex_text(h, sizeof h, a, n, 38));
  if (n < 8 || n > INSIDE_SETTINGS || a[0] != 1) return;
  for (int set = 0; set < 2; set++) {
    for (int c = set ? k < n ? a[k++] : 0 : a[5] & 31; c > 0; c--) {
      u32 l = k + 2 <= n ? (u32)a[k] << 8 | a[k + 1] : ~0u;
      if (l > n - k - 2 || k + 2 > n || m + 4 + l > sizeof o) { LOGE("[map] settings that cannot be read"); return; }
      if (!set && !good) good = h264_read_sps(&s, a + k + 2, l);
      memset(o + m, 0, 3); o[m + 3] = 1; memcpy(o + m + 4, a + k + 2, l);
      m += 4 + l; k += 2 + l;
    }
  }
  if (!good || s.width < 16 || s.height < 16 || s.width > 1280 || s.height > 1024) { LOGE("[map] a stream that cannot be shown"); return; }
  if (!running || s.width != shape.width || s.height != shape.height) {
    shape = s; running = 1;
    LOG("[map] the iPhone sends %dx%d, profile %d, level %d", s.width, s.height, s.profile, s.level);
    map_start((s.width + 15) & ~15, (s.height + 15) & ~15, 0, 0, s.width, s.height);
  }
  need_key = 1;
  map_push(o, m, now, 1);
}

static void picture(u8 *p, u32 n, u32 now)
{
  h264_info i;
  if (!running) return;
  if (map_lost) { map_lost = 0; broken("a broken picture"); }
  h264_take(&i, p, n);
  if (!i.starts || i.bad) return;
  if (need_key && !(i.types & 1 << 5)) return;
  if (wants_key && asks) { LOG("[map] a whole picture came %u ms after it was asked for", now - asked_at); map_asking(0); }
  need_key = over = wants_key = asks = 0; frames++;
  map_push(p, n, now, 0);
}

static int from_ring(u32 from, u8 *to, u32 n)
{
  u32 k = from & (INSIDE_RING - 1), first = INSIDE_RING - k < n ? INSIDE_RING - k : n, ring = 0;
  return dipo_peek(AT(ring), &ring, 4) && ring && dipo_peek(ring + k, to, first) && (first == n || dipo_peek(ring, to + first, n - first));
}

static void begin(u32 now)                             /* a stream that runs already, or a new one */
{
  u32 n = 0, start = 0, put = 0;
  if (!record && !(record = ihu_alloc(INSIDE_ROOM + 8))) return;
  running = 0; frames = 0; need_key = over = wants_key = asks = asks_all = 0; began_at = now;
  if (!dipo_peek(AT(start), &start, 4) || !dipo_peek(AT(put), &put, 4)) return;
  at = start;
  if (put - start <= INSIDE_RING) return;              /* all of it is there still */
  at = put;
  if (dipo_peek(AT(settings_bytes), &n, 4) && n && n <= INSIDE_SETTINGS && dipo_peek(AT(settings), record, n)) settings(record, n, now);
  broken("its first picture is gone");
}

static void take(u32 now)
{
  u32 put, head[2];
  if (!record || !dipo_peek(AT(put), &put, 4)) return;
  while (at != put && !(running && map_room() < 2)) {
    u32 whole = 0;
    int ok = put - at <= INSIDE_RING && from_ring(at, (u8 *)head, 8) && head[0] <= INSIDE_ROOM && (whole = (head[0] + 3) & ~3u) + 8 <= put - at && from_ring(at + 8, record, whole);
    u32 then = put;
    if (!ok || !dipo_peek(AT(put), &then, 4) || then - at > INSIDE_RING) { at = then; broken("too late for a picture"); return; }
    at += 8 + whole;
    if (head[1] == 1) settings(record, head[0], now); else picture(record, head[0], now);
  }
}

static void stop(void) { if (running) map_stop(); running = 0; }

static int stream, active, told, lost;                 /* the iPhone sends; `on` has reached DiPO.exe; the rate it was told, -1: none; it was unplugged while it sent */
/* ---- adapters that mix up the two screens ----
 * An adapter in the iPhone's place, for CarPlay without a cable, can take the second screen for the first. It then has the iPhone draw the middle screen in the
 * map's size, whatever size that one is told, and never asks for the map: a small picture here, and a torn one on the car's own CarPlay page, which expects
 * its own size (both seen in a car). No iPhone is told that size for its middle screen. So what such an adapter says of itself is kept, and from its next connection on it
 * is told of one screen, while an iPhone, or an adapter that asks for the map, has the map as ever. */
static struct { u32 who, left_out, has, number[INSIDE_NUMBERS], from_mac; } it;      /* who is connected */
typedef char it_check[__builtin_offsetof(inside, from_mac) - __builtin_offsetof(inside, who) + 4 == sizeof it ? 1 : -1];
static u32 not_for[INSIDE_KNOWN], asks_for_map;        /* those that are kept, the newest first; one that did ask for the map */
static int mixes(void) { u32 n = 0; return !unseen && dipo_peek(AT(mixed), &n, 4) && n && n == is.sessions; }      /* the one that is connected has mixed them up, perhaps before this start of the app */
static void known_ones(int keep)
{
  for (int i = 0; i < INSIDE_KNOWN; i++) {
    wchar_t name[16];
    wsprintfW(name, L"map-not-%d", i); keep_mark(name, 0);      /* of the versions that told no adapter which screen is which: each of those may try once more */
    wsprintfW(name, L"map-one-%d", i);
    if (!keep) not_for[i] = noted(name, 0); else if (not_for[i]) noted(name, not_for[i]); else keep_mark(name, 0);
  }
}
static int no_map_for(u32 who, int from_now_on)        /* 0: there is nothing to know it by */
{
  int n = 0;
  u32 all[INSIDE_KNOWN + 1] = { 0 };
  if (from_now_on) all[n++] = who;
  for (int i = 0; i < INSIDE_KNOWN; i++) if (not_for[i] && not_for[i] != who) all[n++] = not_for[i];
  memcpy(not_for, all, sizeof not_for);
  known_ones(1);
  return dipo_poke(AT(not_for), not_for, sizeof not_for);
}
/* It waits to be asked for its screen, as an iPhone does, and no adapter that was seen: so it only says the same of itself as one of those.
 * `it` is the one that is connected only while the map is on: without that nobody puts our pointers into a new server, and what is there is of the one before (in a car the adapter was forgotten so) */
void map_iphone(void)
{
  if (!there || !on || unseen || !dipo_peek(AT(who), &it, sizeof it) || !it.left_out) return;
  LOG("[map] this one waits to be asked for its screen, as an iPhone: it is told of the map from its next connection on");
  it.left_out = 0; told = -1;
  no_map_for(it.who, 0);
}

/* ---- */
static void give_up(int why) { LOGE("[map] turned off: %d", why); stop(); on = 0; dim_state = why; map_mark(0); }

static int stream_now(void) { return stream; }
static int here(u32 yes)                               /* a sign of life, without which no iPhone is told of the second screen: see heard() in inside.c */
{
  u32 time = yes ? GetTickCount() | 1 : 0;
  return dipo_poke(AT(on), &time, 4);
}
/* The app ends, and the car's own CarPlay page may come up: whoever connects from now on is told of one screen, as without this app. A phone that was told of two
 * just before is answered all the same. */
void map_leave(void) { if (there) here(0); }
static int tell(u32 want)                              /* what the next iPhone is to be told */
{
  u32 rate = (u32)dim_rate;
  char url[sizeof ((inside *)0)->url] = { 0 };
  static int read;
  if (!read) { read = 1; known_ones(0); }
  fmt(url, sizeof url, "%s", URL);
  return dipo_poke(AT(url), url, sizeof url) && dipo_poke(AT(fps), &rate, 4) && dipo_poke(AT(not_for), not_for, sizeof not_for) && here(want);
}

/* ---- two fingers ----
 * What is told and sent is in inside.c, which finger is where in two.c. Its code is in DiPO.exe only while the map is on, and it is told only with the large size, so to
 * an iPhone that this app will show: the car's own page sends for one finger, which does not fit the description that is told with TWO_INSTEAD. */
volatile int two_state, two_mode;
static volatile int two_is;                            /* how the iPhone that is connected was told, 0: not */
static int two_said, two_can, two_both;                /* what the next one is told; the functions for it are there; both fingers have been down */
static u32 two_in, two_trial;                          /* the memory that this is said of; since when a connection with it is tried */
static struct { u32 told, tried, step, gets, devices, sends, send_errors, send_error, skipped, why; } two, two_before;
typedef char two_check[__builtin_offsetof(inside, why) - __builtin_offsetof(inside, told_two) + 4 == sizeof two ? 1 : -1];

static int two_wants(void) { return two_mode && on && (carplay_size == 1 || carplay_size == 2); }
int two_told(void) { return two_is; }
void two_was(int mode) { two_mode = mode; }
void carplay_two(int mode)
{
  two_mode = mode < 0 || mode > 2 ? 0 : mode;
  if (two_mode) noted(L"two", 1); else keep_mark(L"two", 0);      /* the test before this one kept 1 or 2 there, for the way */
  keep_mark(L"two-plain", two_mode == 2);
  two_state = 0;
}
static void two_try(int yes) { two_trial = yes ? GetTickCount() | 1 : 0; keep_mark(L"two-try", yes); }      /* found at the next start: the unit went down with it */

void two_send(u8 (*r)[TWO_REPORT], int n)              /* on the fingers' thread */
{
  u32 put;
  if (!there || !dipo_peek(AT(put_two), &put, 4)) return;
  for (int i = 0; i < n; i++) {
    if (r[i][1] && r[i][7] && !two_both++) LOG("[two] both fingers are down");
    if (!dipo_poke(AT(report) + put % TWO_THINGS * TWO_REPORT, r[i], TWO_REPORT) || (put++, !dipo_poke(AT(put_two), &put, 4))) return;
  }
}

static void two_says(void)                             /* all that is needed to see what was not as expected. A description says nothing of its owner */
{
  static const char *const STEP[] = { "nothing", "the car names no list of devices", "no touch screen was found among them", "how references are counted was not found", "the new list could not be made", "it is told" };
  static const char *const WHY[] = { "an iPhone on the cable", "it has not said what it is", "an adapter", "no iOS that takes two" };
  static two_seen s;
  static char t[600];
  u32 count[2] = { 0 };
  dipo_peek(AT(count_at), count, sizeof count);
  LOG("[two] way %d (%s), time %u: %s; %u devices, had by their %s; references at %d, by %x", two.why ? TWO_BESIDE : TWO_INSTEAD, two.why <= FOR_OLDER ? WHY[two.why] : "?", two.tried, two.step <= TWO_DONE ? STEP[two.step] : "?", two.devices, two.gets ? "names" : "kind", (int)count[0] - TWO_FRONT, count[1]);
  for (u32 i = 0; i < two.devices && i < TWO_DEVICES; i++) {
    if (!dipo_peek(AT(seen) + i * sizeof s, &s, sizeof s)) return;
    int n = 0;
    for (int k = 0; k < TWO_WORDS; k++) n += fmt(t + n, (int)sizeof t - n, " %x", s.words[k]);
    LOG("[two] device %u: the object at %x:%s", i, s.object, t);
    if (s.bytes) LOG("[two] %u bytes at %x: %s", s.bytes, s.at, hex_text(t, sizeof t, s.first, s.bytes < sizeof s.first ? s.bytes : sizeof s.first, sizeof s.first));
  }
}

static void two_beat(u32 now, int session)
{
  static u32 looked, said_at;
  static int is_was;
  int phone = session == 3 || session == 4;
  if (now - looked < 100) return;
  looked = now;
  if (there) {
    u32 has[2] = { 0 };
    if (two_in != there) {
      if (!dipo_peek(AT(does[DO_BAD]), has, sizeof has) || !dipo_peek(AT(told_two), &two_before, sizeof two_before)) return;
      two_in = there; two_can = has[0] && has[1]; two_said = -1;
    }
    int want = two_can ? two_wants() : 0;
    if (want != two_said && dipo_poke(AT(two), &want, 4)) { two_said = want; LOG("[two] the next iPhone is told of %s", want ? "a touch screen for two fingers" : "the car's touch screen"); }
    if (!dipo_peek(AT(told_two), &two, sizeof two)) return;
    if (two.tried != two_before.tried) two_says();
    if (now - said_at >= 5000 && (two.sends != two_before.sends || two.send_errors != two_before.send_errors)) {
      said_at = now; LOG("[two] sent %u, left out %u; errors %u, the last one %x", two.sends, two.skipped, two.send_errors, two.send_error);
      two_before = two;
    }
    two_before.tried = two.tried;
  }
  two_is = there && phone && !unseen ? (int)two.told : 0;
  if (two_is && !is_was) { two_both = 0; two_try(1); LOG("[two] this one was told of two fingers"); }
  if (two_trial && (!two_is || (carplay_live == LIVE_YES && now - two_trial > 15000))) two_try(0);
  is_was = two_is;
  if (!two_mode) { if (two_state != TWO_GIVEN_UP) two_state = TWO_OFF; }
  else two_state = !on ? TWO_NO_MAP : !there ? TWO_WAITS : !two_can || (phone && !two_is && two.tried && two.step != TWO_DONE) ? TWO_NOT : !phone ? TWO_WAITS : !two_is ? TWO_REPLUG : two_both ? TWO_SENT : TWO_TOLD;
}
static void two_gone(void)                             /* DiPO.exe has ended */
{
  if (two_trial) { LOGE("[two] DiPO.exe has ended right after an iPhone was told of two fingers: turned off"); two_try(0); carplay_two(0); two_state = TWO_GIVEN_UP; }
  two_is = 0; two_in = 0;
}

int map_gap(void) { return dim_rate > 30 ? 15 : 30; }  /* ms from one picture on the driver display to the next, at least: its chip takes over a new one 60 times a second */

/* The middle screen comes first. Step 1: the map is not drawn any more, and the car's own is there again. Step 2: it is not decoded any more
 * either, which is not to be undone before the iPhone connects anew. */
static void step_aside(const char *why)
{
  strikes = 0;
  if (!slow++) { LOGE("[map] the middle screen falls behind beside it (%s): not drawn any more", why); display_show(0); }
  else { LOGE("[map] and still does (%s): not decoded any more either", why); stop(); over = 1; }
}
/* at once: pictures of the middle screen wait for their decoder. Not in its first three seconds, as they wait there until the decoder is open */
static void look_at_middle(u32 now)
{
  static u32 live_since, full_since;
  if (carplay_live != LIVE_YES) { live_since = full_since = 0; return; }
  if (!live_since) live_since = now | 1;
  if (!stream || slow > 1 || now - live_since < 3000 || video_waits() <= 10) { full_since = 0; return; }
  if (!full_since) full_since = now | 1;
  if ((int)(now - full_since) >= (slow ? 300 : 100)) { full_since = 0; step_aside("its pictures wait"); }
}
/* and every five seconds, how it does on the whole: two bad times in a row are one too many */
void dim_watch(u32 came, u32 decoded, u32 drawn)
{
  int bad = (came >= 10 && decoded * 100 < came * 85) || (came >= 30 && drawn < 20);
  if (!on || !stream || slow > 1 || !bad) { strikes = 0; return; }
  LOG("[map] the middle screen does badly beside it: a second, %u came, %u decoded, %u drawn", came, decoded, drawn);
  if (++strikes == 2) step_aside("on the whole");
}

static void numbers(u32 now)                           /* every five seconds: what it does and what it takes */
{
  static u32 from, frames_then, pictures_then, drawn_then, ms_then, drawing_then;
  u32 t = now - from;
  if (from && t < 5000) return;
  if (from && t < 8000 && stream && frames > frames_then)
    LOG("[map] a second: %u came, %u ready, %u drawn; the processor was at it for %u ms, drawing took %u ms; %d places free", (frames - frames_then) * 1000 / t, (map_pictures - pictures_then) * 1000 / t,
        (display_drawn - drawn_then) * 1000 / t, (map_ms - ms_then) * 1000 / t, (display_ms - drawing_then) * 1000 / t, map_room());
  from = now | 1; frames_then = frames; pictures_then = map_pictures; drawn_then = display_drawn; ms_then = map_ms; drawing_then = display_ms;
}

void map_beat(u32 now, int session)                    /* session: 3, 4: an iPhone is connected with CarPlay */
{
  static u32 looked, taken, drawn_at, tries_at, held, since, attached;
  static int tries, phone_was;
  static u32 looked_back;
  two_beat(now, session);
  if (look_back && now - looked_back >= 1000) { looked_back = now; look_back = !display_left(); }
  if (changed) {
    changed = 0; tries = 0; slow = slow > 1 ? slow : 0; strikes = 0;
    if (there) tell((u32)on);
    if (!on) dim_state = DIM_OFF;
    else if (dim_state <= 0) dim_state = DIM_WAITS;
  }
  if (!on) {                                           /* what the iPhone sends already is decoded on, unseen: turned on again, it needs every picture */
    if (display_state == DISPLAY_MAP) display_show(0);
    if (!active || now - taken < 8) return;
    taken = now;
    if (!dipo_peek(AT(infos), &is, sizeof is) || is.came != was.came || is.came == is.ended) { stop(); active = stream = 0; return; }
    if (stream && slow < 2) take(now);
    return;
  }
  if (!there) {
    if (tried && now - tried < 100) return;            /* the iPhone asks soon after there is a server */
    tried = now | 1;
    int r = install();
    if (r < 0) { give_up(r); return; }
    if (!r) return;
    active = 0; told = dim_rate;
  }
  if (now - attached >= 30) { attached = now; attach(); }
  if (!active) {
    if (!dipo_peek(AT(infos), &is, sizeof is) || !tell(1)) { map_gone(); return; }
    if (!dipo_peek(AT(who), &it, sizeof it)) return;
    was = is; active = 1; since = now; lost = !is.port;      /* no port: whoever sent what is there has gone, and the phone that is there now has asked for no map */
    stream = is.came != is.ended && !lost;             /* turned on again, or the app was started anew, while it is sent */
    if (stream) begin(now); else told = -1;
  }
  static u32 here_at;
  if (now - here_at >= 1000) { here_at = now; here(1); }
  int phone = session == 3 || session == 4;
  if (phone_was && !phone) {                           /* a pulled cable does not end the stream inside: it waits on */
    static const u32 no = 0;
    lost = 1;
    dipo_poke(AT(key_wanted), &no, 4);                 /* the session that it would be asked with is gone */
    map_asking(0);
  }
  phone_was = phone;
  if (now - looked >= 100) {
    looked = now;
    if (!dipo_peek(AT(infos), &is, sizeof is)) return;
    if (memcmp(&is, &was, sizeof is))
      LOG("[map] told %u times, connected %u, asked for streams %u, for the map %u; the stream has come %u, ended %u; port %u, kind of key %u, bad %u, error %x", is.infos, is.sessions, is.setups, is.asked, is.came, is.ended, is.port, is.sealed, is.bad, is.error);
    if (is.sessions != was.sessions || is.setups != was.setups) {
      u32 then = it.who;
      unseen = 0;
      if (dipo_peek(AT(who), &it, sizeof it) && (it.who != then || is.sessions != was.sessions))
        LOG("[map] who connects is %x: words %x, numbers %u %u %u%s%s", it.who, it.has, it.number[0], it.number[1], it.number[2], it.from_mac ? ", an address as Linux makes it" : "",
            it.left_out ? ": known to mix up the two screens, so it is told of one" : "");
    }
    if (is.asked != was.asked) asks_for_map = it.who;
    if (is.infos != was.infos) {
      u32 label = 0;
      if (dipo_peek(AT(labelled), &label, 4)) LOG("[map] told of the second screen %s", label ? "as an adapter: that it is of type 111, and the instrument cluster" : "as an iPhone: not of which type it is");
      told = dim_rate; since = now;
      map_trying(1);
      if (!phone && (!tries_at || now - tries_at > 5000)) { tries_at = now | 1; tries++; }
    }
    if (!phone) held = 0; else if (!held) held = now | 1; else if (now - held > 20000 && now - held < 21000) { tries = 0; map_trying(0); }
    if (tries > 3) { was = is; tell(0); active = 0; give_up(DIM_GIVEN_UP); return; }
    if (is.came != was.came) { stop(); begin(now); lost = 0; slow = strikes = 0; }
    stream = is.came != is.ended && !lost;
    if (!stream) stop();
    was = is;
    int live = stream && frames && !need_key && !map_failed && !slow;
    dim_state = phone && !unseen && (it.left_out || mixes()) ? DIM_NOT_THIS : stream && map_failed ? DIM_NO_DECODER : slow ? DIM_TOO_SLOW : !phone && !stream ? DIM_WAITS : told != dim_rate || (stream && over) ? DIM_REPLUG : live ? DIM_LIVE : (stream && wants_key) || now - since < 20000 ? DIM_ASKED : DIM_NONE;
    if (live && display_state <= 0 && (display_state != DISPLAY_NONE || !drawn_at || now - drawn_at > 10000)) { drawn_at = now | 1; display_show(1); }
    if (!live && display_state == DISPLAY_MAP) display_show(0);
    numbers(now);
  }
  look_at_middle(now);
  if (stream && slow < 2 && now - taken >= 8) { taken = now; take(now); }
  ask_for_key(now, session);
}

void map_middle(int w, int h)                          /* the middle screen's picture has come, in this size: see "adapters that mix up the two screens" */
{
  if (!there || w != MAP_W || h != MAP_H) return;
  if (mixes()) return;                                 /* noticed already: it draws in that size until it connects anew */
  LOGE("[map] the middle screen comes in the map's size, %dx%d: an adapter that mixes up the two", w, h);
  if (on) map_trying(0);                               /* it has connected */
  if (unseen || !dipo_peek(AT(infos), &is, sizeof is) || !dipo_peek(AT(who), &it, sizeof it) || !it.who) return;      /* told by the version before this one: its next connection says who it is */
  static u32 before;                                   /* `sessions` when the last one was noticed */
  const char *why = before && is.sessions == before + 1 ? "the one before it said something else" : it.who == asks_for_map ? "one that asks for the map says the same" : 0;
  for (int i = 0; i < INSIDE_KNOWN; i++) if (not_for[i] == it.who) why = "it is known already, and was told of the second screen all the same";
  before = is.sessions;
  if (!why && no_map_for(it.who, 1)) {
    dipo_poke(AT(mixed), &is.sessions, 4);
    LOG("[map] %x is told of one screen from its next connection on", it.who);
    return;
  }
  if (!on) return;
  LOGE("[map] what it says of itself is of no use: %s", why);
  tell(0); active = 0;
  give_up(DIM_MIXED_UP);
}

void map_gone(void) { two_gone(); stop(); stream = active = 0; there = 0; tried = 0; if (on) dim_state = DIM_WAITS; }      /* DiPO.exe has ended, and with it all that was in it */
/* An orderly end: the unit did not go down, so no mark may tell the next start that it did. The map's decoder takes its own away as it closes, and
 * map_closed() waits for that only if it has been stopped. */
void map_end(void) { stop(); map_trying(0); map_asking(0); if (two_trial) two_try(0); }
void dim_map(int rate)
{
  if (rate) dim_rate = rate > 30 ? 60 : 30;
  on = rate != 0; map_mark(rate ? dim_rate : 0); changed = 1;
  no_asking = 0; keep_mark(L"key-bad", 0);             /* chosen anew: it may be tried again */
}
void dim_way(int chip) { dim_chip = chip != 0; keep_mark(L"map-chip", dim_chip); }      /* from the next connection on: another decoder would need a whole picture */
void map_was_on(int rate) { look_back = 1; no_asking = has_mark(L"key-bad"); dim_rate = rate; dim_state = DIM_WAITS; on = 1; changed = 1; }
