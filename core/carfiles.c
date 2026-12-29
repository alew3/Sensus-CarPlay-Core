/* carfiles.c - the unit's own programs for CarPlay go to a USB stick once, beside the logs: only while the test for two fingers is on, and only to a stick on which
 * somebody has made the folder for logs, see log.c. They are read, never changed. How DipoClient.dll keeps and sends a touch has to be read there, as no log can
 * tell it. They are the car maker's: they are for whoever owns the car to look into, and not to be passed on. */
#include "internal.h"

enum { FILES = 3, NEEDED = 2, PIECE = 16384 };
volatile int carplay_files;
static const wchar_t *const NAME[FILES] = { L"DipoClient.dll", L"DiPO.exe", L"IPILib.dll" };
typedef struct { HANDLE h; u32 at, left; } source;     /* a file; without one: what DiPO.exe has loaded of it */

static HANDLE reads(const wchar_t *path) { return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0); }
static HANDLE find(const wchar_t *name)                /* in \SD2\APL, or in the folder APL of another part of the unit's memory */
{
  static WIN32_FIND_DATAW r;
  static wchar_t path[340];
  wsprintfW(path, L"\\SD2\\APL\\%s", name);
  HANDLE f = reads(path), h = f == INVALID_HANDLE_VALUE ? FindFirstFileW(L"\\*", &r) : INVALID_HANDLE_VALUE;
  if (h == INVALID_HANDLE_VALUE) return f;
  do {
    wsprintfW(path, L"\\%s\\APL\\%s", r.cFileName, name);
    if (r.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) f = reads(path);
  } while (f == INVALID_HANDLE_VALUE && FindNextFileW(h, &r));
  FindClose(h);
  return f;
}
static int next(source *s, BYTE *to, DWORD *n)
{
  if (s->h != INVALID_HANDLE_VALUE) return ReadFile(s->h, to, PIECE, n, 0);
  *n = s->left < PIECE ? s->left : PIECE;
  for (DWORD k = 0; k < *n; k += 4096) if (!dipo_peek(s->at + k, to + k, 4096)) memset(to + k, 0, 4096);
  s->at += *n; s->left -= *n;
  return 1;
}

static int copied(const wchar_t *folder, int i)        /* 1: it is on the stick, whole */
{
  static BYTE piece[PIECE];
  static wchar_t to[340], half[340];
  static int said;
  source s = { find(NAME[i]), 0, 0 };
  const wchar_t *kind = L"";
  DWORD size, n = 0, put, all = 0, sum = 0x811C9DC5u;
  if (s.h == INVALID_HANDLE_VALUE) {
    u32 ui = 0;
    if (i == 0 && dipo_ui && dipo_peek(dipo_ui, &ui, 4) && ui > 0x100000) { s.at = ui - 0x730E8; s.left = 0xC0000; }
    if (i == 1 && dipo_ui) { s.at = 0x10000; s.left = 0xD0000; }
    if (!(said & 1 << i)) LOG("[files] %S cannot be read%s", NAME[i], s.left ? ": what is loaded of it is taken" : "");
    said |= 1 << i;
    if (!s.left) return 0;
    kind = L".mem";
  }
  size = s.left ? s.left : GetFileSize(s.h, 0);
  wsprintfW(to, L"%s\\car", folder); CreateDirectoryW(to, 0);
  wsprintfW(to, L"%s\\car\\%s%s", folder, NAME[i], kind);
  wsprintfW(half, L"%s\\car\\%s.part", folder, NAME[i]);      /* one with its right name is whole */
  HANDLE h = reads(to);
  if (h != INVALID_HANDLE_VALUE) { n = GetFileSize(h, 0); CloseHandle(h); }
  int ok = n == size, had = ok;
  if (!ok) {
    DeleteFileW(to);
    h = CreateFileW(half, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    ok = h != INVALID_HANDLE_VALUE;
    while (ok && next(&s, piece, &n) && n) {
      ok = WriteFile(h, piece, n, &put, 0) && put == n;
      for (DWORD k = 0; k < n; k++) sum = (sum ^ piece[k]) * 0x01000193u;
      all += n;
    }
    if (h != INVALID_HANDLE_VALUE) { FlushFileBuffers(h); CloseHandle(h); }
    ok = ok && all == size && MoveFileW(half, to);
    if (!ok) DeleteFileW(half);
  }
  if (s.h != INVALID_HANDLE_VALUE) CloseHandle(s.h);
  if (!had && (ok || !(said & 8 << i))) LOG("[files] %S%S, %u bytes, sum %x: %s", NAME[i], kind, size, sum, ok ? "it is on the stick" : "the stick did not take it");
  if (!ok) said |= 8 << i;
  return ok;
}

void car_files(const wchar_t *folder)
{
  int have = 0;
  if (!two_way) return;
  for (int i = 0; i < FILES; i++) {
    if (copied(folder, i)) have += i < NEEDED;
    else if (i < NEEDED) break;                        /* a stick takes nothing while something is plugged in beside it */
  }
  carplay_files = have == NEEDED;
}
