/* log.c - the log. A line goes into memory and a thread takes it to the disk five times a second, so writing one costs no time
 * where it is written. Every run has a file of its own in data\out, and only the last ones are kept. Nothing private belongs into a line.
 * From SensusMirror. If the app gives a name for it, the lines also go to the folder that all apps share (ihu/applog.h), where a log collector finds them. */
#include "internal.h"
#include "../ihu/applog.h"

#define ROOM (512 * 1024u)
#define FILE_MOST (6u * 1024 * 1024)                   /* then only what matters, and nothing after twice that */
#define RUNS 9                                         /* older ones that are kept */
#define OLD_MOST (3 * (2 * FILE_MOST + ROOM))          /* but no more than this of them together: three of the longest */
const core_app *core;
static wchar_t g_out[300];
static lock lk;
static char *mem;
static u32 put_at, got_at, lost, written;
static volatile u32 on_disk;                           /* up to where of put_at */
static wchar_t file[340];
static HANDLE out = INVALID_HANDLE_VALUE;
static int started, run;
static HANDLE wake;

void log_line(int level, const char *f, ...)
{
  char t[1100];
  u32 now = GetTickCount();
  va_list ap;
  if (!started) return;
  int n = fmt(t, sizeof t, "%5d.%03d %s ", now / 1000, now % 1000, level == LOG_ERROR ? "ERROR" : level == LOG_INFO ? "     " : "    .");
  va_start(ap, f);
  n += fmt_v(t + n, (int)sizeof t - n - 2, f, ap);
  va_end(ap);
  t[n] = 0;
  lock_in(&lk);
  if ((level != LOG_DETAIL || written < FILE_MOST) && written < 2 * FILE_MOST) {
    t[n++] = '\r'; t[n++] = '\n';
    if (ROOM - (put_at - got_at) < (u32)n) lost++;
    else for (int i = 0; i < n; i++) mem[(put_at + (u32)i) % ROOM] = t[i];
    if (ROOM - (put_at - got_at) >= (u32)n) put_at += (u32)n;
  }
  lock_out(&lk);
}

static void to_disk(void)
{
  static char piece[16384];
  for (;;) {
    u32 n, l;
    lock_in(&lk);
    n = put_at - got_at;
    if (n > sizeof piece) n = sizeof piece;
    for (u32 i = 0; i < n; i++) piece[i] = mem[(got_at + i) % ROOM];
    while (n && piece[n - 1] != '\n') n--;
    got_at += n;
    l = lost; lost = 0;
    lock_out(&lk);
    DWORD put;
    if (l) { char t[80]; int k = fmt(t, sizeof t, "ERROR [log] %u lines lost here: too many at once\r\n", l); WriteFile(out, t, (DWORD)k, &put, 0); applog_write(t, (unsigned)k); }
    if (!n) return;
    if (carplay_plane) trace(PATH_DISK);
    if (out != INVALID_HANDLE_VALUE) { WriteFile(out, piece, n, &put, 0); FlushFileBuffers(out); }
    if (carplay_plane) trace(PATH_DISK_DONE);
    written += n;
    on_disk = got_at;                                  /* log_sync() does not wait for the other file */
    applog_write(piece, n);                             /* does nothing if applog_start() was not called or failed */
  }
}

/* a crash: written straight to the file, as there may be no later. The addresses are counted from ihu_main, whose place is in the log. */
static LONG on_crash(void **info)
{
  static int count;
  static char t[900];
  const DWORD *r = info[0], *c = info[1];              /* EXCEPTION_RECORD; CONTEXT: flags, r0 to r12, sp, lr, pc, psr */
  DWORD put;
  if (r[0] >> 30 == 3 && r[0] != 0xE06D7363) { display_crashed(); carplay_crashed(); }      /* first of all: the driver display is the car's again, and so is the size. Not for a C++ throw, which is caught */
  if (count++ > 5 || out == INVALID_HANDLE_VALUE) return 0;
  int n = fmt(t, sizeof t, "\r\nERROR [crash] code %x at %x, address %x %x\r\n", r[0], r[3], r[4] ? r[5] : 0, r[4] > 1 ? r[6] : 0);
  for (int i = 1; i <= 17; i++) n += fmt(t + n, (int)sizeof t - n, "%s=%x ", i == 14 ? "sp" : i == 15 ? "lr" : i == 16 ? "pc" : i == 17 ? "psr" : i > 10 ? "r1+" : "r", c[i]);
  n += fmt(t + n, (int)sizeof t - n, "\r\nthis program's ihu_main is at %x; stack:", (u32)ihu_main);
  if (c[14] && !(c[14] & 3)) for (int i = 0; i < 24 && ((c[14] + 4u * (u32)i) & 0xFFF || !i); i++) n += fmt(t + n, (int)sizeof t - n, " %x", ((const DWORD *)c[14])[i]);
  n += fmt(t + n, (int)sizeof t - n, "\r\n");
  WriteFile(out, t, (DWORD)n, &put, 0);
  FlushFileBuffers(out);
  applog_write(t, (unsigned)n);
  return 0;                                            /* EXCEPTION_CONTINUE_SEARCH */
}

static DWORD log_thread(void *unused)
{
  (void)unused;
  touch_stack(6);
  for (;; WaitForSingleObject(wake, 200)) to_disk();
  return 0;
}

/* The logs, also to a USB stick on which somebody has made the folder that the app names: nothing goes to any other stick. A thread of its own, less urgent
 * than all that the middle screen needs, and without any lock, as a stick may be slow. It may also be full, or be pulled out at any moment.
 * It is not touched at all while an iPhone or an adapter is plugged in: a stick beside one was found damaged after a drive, and nothing explains that yet. */
static u32 poured;                                     /* bytes */
static HANDLE log_open(const wchar_t *path) { return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0); }

static int full;                                       /* the last one that did not take everything had no room for it */
enum { DISK_FULL = 112 };                              /* what GetLastError() says then */
/* What the stick does not have yet of a log is added to its file there; nothing is written again. A file that begins otherwise is from another unit, and is
 * replaced. Closes `from`. 0: the stick is full, or gone, or something was plugged in; 1: it has all of it now; 2: the same, and it had the file before */
static int to_stick(HANDLE from, const wchar_t *path, int old)
{
  static BYTE piece[16384];
  char is[160], was[160];
  DWORD n = 0, m = 0, put;
  int had = 0, all = 0, ok = 1;
  if (from == INVALID_HANDLE_VALUE) return 1;          /* there are not that many older ones */
  if (phone_plugged()) { CloseHandle(from); return full = 0; }
  HANDLE to = log_open(path);
  if (to != INVALID_HANDLE_VALUE) {
    had = ReadFile(from, is, sizeof is, &n, 0) && ReadFile(to, was, sizeof was, &m, 0) && m <= n && !memcmp(is, was, m);
    all = had && GetFileSize(to, 0) >= GetFileSize(from, 0);
    CloseHandle(to);
  }
  if (!all) {
    to = CreateFileW(path, GENERIC_WRITE, 0, 0, had ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    ok = to != INVALID_HANDLE_VALUE;
    if (ok) {
      SetFilePointer(from, (LONG)SetFilePointer(to, 0, 0, 2), 0, 0);
      while (ok && ReadFile(from, piece, sizeof piece, &n, 0) && n) {
        if (phone_plugged()) { ok = full = 0; break; }
        ok = WriteFile(to, piece, n, &put, 0);
        full = ok ? put < n : GetLastError() == DISK_FULL;
        ok = ok && !full; poured += n;
      }
      FlushFileBuffers(to);
      CloseHandle(to);
      if (!ok && old && !had && !phone_plugged()) DeleteFileW(path);      /* half of an older one: its room is for this run's */
    }
  }
  CloseHandle(from);
  return ok ? 1 + had : 0;
}

/* The logs in the folder that all apps share move on by one name with each start. So on the stick each is named after the numbers in its first line, and stays
 * there when it is gone from the unit: "==== Weather view, 2026-12-26 09:05:07 UTC by the unit's clock, 71 s after ..." is shared-2026-12-26-09-05-07-71.log */
static HANDLE shared_open(int back, wchar_t *path, const wchar_t *folder)
{
  char line[160];
  wchar_t name[40];
  DWORD n = 0;
  int k = 0, gap = 0;
  applog_path(path, back);
  HANDLE h = log_open(path);
  if (h != INVALID_HANDLE_VALUE) ReadFile(h, line, sizeof line, &n, 0);
  for (DWORD i = 0; i < n && line[i] != '\n' && k < 30; i++) {
    if (line[i] < '0' || line[i] > '9') { gap = k; continue; }
    if (gap) name[k++] = '-';
    name[k++] = (wchar_t)line[i]; gap = 0;
  }
  name[k] = 0;
  if (n) SetFilePointer(h, 0, 0, 0);
  wsprintfW(path, L"%s\\shared-%s.log", folder, name);
  return h;
}

static void logs_to_stick(const wchar_t *stick)
{
  static int again;                                    /* it does not have all of the older ones: it was pulled out, or something was plugged in meanwhile */
  wchar_t folder[340], mine[340], path[340];
  wsprintfW(folder, L"\\%s\\%s", stick, core->stick_logs);
  if (GetFileAttributesW(folder) == 0xFFFFFFFFu) return;
  wsprintfW(mine, L"%s\\view-%04d.log", folder, run);
  int ok = to_stick(log_open(file), mine, 0);
  if (ok == 2 && !again) return;                       /* a stick that has this run's log has the older ones too */
  u32 t = GetTickCount(), before = poured;
  for (int i = APPLOG_OLD + RUNS; ok && i; i--) {      /* the shared ones first. The oldest first, as it is the next to go */
    HANDLE h;
    if (i > RUNS) h = shared_open(i - RUNS, path, folder);
    else {
      wsprintfW(path, L"%s\\view-%04d.log", g_out, run - i);
      h = log_open(path);
      wsprintfW(path, L"%s\\view-%04d.log", folder, run - i);
    }
    ok = to_stick(h, path, 1);
    to_stick(log_open(file), mine, 0);                 /* and what this run has said meanwhile */
  }
  again = !ok && !full;                                /* one that is full is not tried again */
  if (poured != before) LOG("[log] to \\%S: %u kB in %u ms%s", stick, (poured - before) / 1024, GetTickCount() - t, ok ? "" : phone_plugged() ? ", then something was plugged in" : ", then it was full or gone");
}

static DWORD stick_thread(void *unused)
{
  static WIN32_FIND_DATAW r;
  (void)unused;
  touch_stack(4);
  for (;;) {
    Sleep(10000);
    if (phone_plugged()) continue;
    HANDLE h = FindFirstFileW(L"\\UH*", &r);
    if (h == INVALID_HANDLE_VALUE) continue;
    do if (r.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) logs_to_stick(r.cFileName); while (FindNextFileW(h, &r));
    FindClose(h);
  }
  return 0;
}

static int number_of(const wchar_t *name)              /* "view-0012.log" -> 12, anything else -1 */
{
  int n = 0;
  for (int i = 0; i < 5; i++) if (name[i] != L"view-"[i]) return -1;
  for (int i = 5; i < 9; i++) { if (name[i] < '0' || name[i] > '9') return -1; n = n * 10 + name[i] - '0'; }
  return n;
}

static void log_start(void)
{
  static u32 size[RUNS];                               /* of the older ones, the newest first */
  WIN32_FIND_DATAW r;
  int last = 0;
  lock_init(&lk);
  mem = ihu_alloc(ROOM);
  wsprintfW(g_out, L"%sout", core->data);
  CreateDirectoryW(g_out, 0);
  wsprintfW(file, L"%s\\*", g_out);
  for (int pass = 0; pass < 2; pass++) {
    HANDLE h = FindFirstFileW(file, &r);
    if (h == INVALID_HANDLE_VALUE) break;
    do {
      int n = number_of(r.cFileName);
      if (n > last) last = n;
      if (pass && n >= 0 && n > last - RUNS) size[last - n] = r.nFileSizeLow;
      else if (pass && !(r.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {      /* old logs */
        wsprintfW(file, L"%s\\%s", g_out, r.cFileName);
        DeleteFileW(file);
      }
    } while (FindNextFileW(h, &r));
    FindClose(h);
  }
  for (u32 i = 0, all = 0; i < RUNS; i++) if ((all += size[i]) > OLD_MOST) { wsprintfW(file, L"%s\\view-%04d.log", g_out, last - (int)i); DeleteFileW(file); }
  run = last = last % 9999 + 1;
  wsprintfW(file, L"%s\\view-%04d.log", g_out, last);
  out = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  started = mem != 0;
  HANDLE unit = LoadLibraryW(L"coredll.dll");
  void *(*fast)(void *, const void *, size_t) = unit ? GetProcAddressW(unit, L"memcpy") : 0;
  void *(*handler)(DWORD, void *) = unit ? GetProcAddressW(unit, L"AddVectoredExceptionHandler") : 0;
  if (fast) copy_fast = fast;
  if (handler) handler(1, on_crash);
  WORD t[8] = { 0 };
  GetLocalTime(t);
  if (core->shared_logs) applog_start(L"\\HDD3", core->shared_logs, L"view");
  LOG("[log] run %d, %04d-%02d-%02d %02d:%02d:%02d by the unit's clock; the numbers in front are seconds since the unit started", last, t[0], t[1], t[3], t[4], t[5], t[6]);
}
void core_start(const core_app *app)
{
  core = app;
  log_start();
  wake = CreateEventW(0, 0, 0, 0);
  thread_start("log", log_thread, 0, 0, 251);
  if (app->stick_logs) thread_start("stick", stick_thread, 0, 0, 252);
}

void log_sync(void)
{
  u32 to = put_at, t = GetTickCount();
  if (wake) SetEvent(wake);
  while ((int)(on_disk - to) < 0 && GetTickCount() - t < 1000) Sleep(2);
}

/* ---- small things that need the log ---- */
__attribute__((noinline)) void touch_stack(int pages)
{
  char page[3800];
  page[0] = page[3799] = (char)pages;
  __asm__ volatile("" : : "r"(page) : "memory");       /* or the compiler keeps only the two bytes */
  if (pages > 1) touch_stack(pages - 1);
  __asm__ volatile("" : : "r"(page) : "memory");       /* not a tail call */
}

void *(*copy_fast)(void *, const void *, size_t) = memcpy;

HANDLE thread_start(const char *name, DWORD (*fn)(void *), void *arg, DWORD stack, int priority)
{
  DWORD id = 0;
  HANDLE th = CreateThread(0, stack, fn, arg, stack ? 0x10000 /* STACK_SIZE_PARAM_IS_A_RESERVATION */ : 0, &id);
  if (!th) { LOGE("[thread] %s cannot be started, error %u", name, GetLastError()); return 0; }
  static int (*set)(HANDLE, int);
  if (!set) { HANDLE unit = LoadLibraryW(L"coredll.dll"); if (unit) set = GetProcAddressW(unit, L"CeSetThreadPriority"); }
  int ok = priority != 251 && set ? set(th, priority) : 1;
  LOGD("[thread] %s: %x, priority %d%s", name, id, priority, ok ? "" : " refused");
  return th;
}

HANDLE dll_load(const char *name)
{
  wchar_t w[80];
  int i = 0;
  for (; name[i] && i < 79; i++) w[i] = (wchar_t)name[i];
  w[i] = 0;
  HANDLE h = LoadLibraryW(w);
  if (h) LOGD("[dll] %s loaded", name); else LOGE("[dll] %s cannot be loaded, error %u", name, GetLastError());
  return h;
}

void *dll_function(HANDLE dll, const char *name)
{
  wchar_t w[220];
  int i = 0;
  if (!dll) return 0;
  for (; name[i] && i < 219; i++) w[i] = (wchar_t)name[i];
  w[i] = 0;
  void *p = GetProcAddressW(dll, w);
  if (!p) LOGE("[dll] there is no %s", name);
  return p;
}
