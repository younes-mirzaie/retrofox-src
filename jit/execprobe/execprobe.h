/* JIT step 0: can this process make memory executable and run code in it?
 *
 * Tries the ways a JIT can get executable memory on Windows (Phone) 8.1, writes a two-
 * instruction Thumb-2 function into it (movs r0, #42; bx lr), flushes the instruction cache and
 * calls it. Every API is looked up at run time (kernelbase, then kernel32), so the same code
 * works in a packaged app (AppContainer, where some imports aren't allowed) and in a native exe
 * started from CMD Injector.
 *
 *   A  VirtualAlloc(PAGE_EXECUTE_READWRITE)                     (what SpiderMonkey asks for)
 *   B  VirtualAlloc(PAGE_READWRITE), then VirtualProtect(PAGE_EXECUTE_READ)   (W^X)
 *   C  one pagefile section mapped twice: a writable view and an executable view
 *      (CreateFileMapping[FromApp] + MapViewOfFile[Ex|FromApp])
 *
 * A call happens only when VirtualQuery says the page is executable. If the OS still refuses
 * to run it, the process faults on that call: the line written just before says which one.
 * Used by xul.dll (RetrofoxExecProbe, run from the app at about:jitprobe) and by
 * jit/execprobe/execprobe.c (the same test as a plain exe). */
#ifndef RFX_EXECPROBE_H
#define RFX_EXECPROBE_H

#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef LPVOID (WINAPI *RfxVirtualAlloc)(LPVOID, SIZE_T, DWORD, DWORD);
typedef BOOL (WINAPI *RfxVirtualProtect)(LPVOID, SIZE_T, DWORD, PDWORD);
typedef BOOL (WINAPI *RfxVirtualFree)(LPVOID, SIZE_T, DWORD);
typedef SIZE_T (WINAPI *RfxVirtualQuery)(LPCVOID, PMEMORY_BASIC_INFORMATION, SIZE_T);
typedef BOOL (WINAPI *RfxFlushIC)(HANDLE, LPCVOID, SIZE_T);
typedef HANDLE (WINAPI *RfxCreateMapping)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
typedef HANDLE (WINAPI *RfxCreateMappingFromApp)(HANDLE, PSECURITY_ATTRIBUTES, ULONG, ULONG64, PCWSTR);
typedef LPVOID (WINAPI *RfxMapView)(HANDLE, DWORD, DWORD, DWORD, SIZE_T);
typedef PVOID (WINAPI *RfxMapViewFromApp)(HANDLE, ULONG, ULONG64, SIZE_T);
typedef BOOL (WINAPI *RfxUnmapView)(LPCVOID);
typedef int (*RfxStub)(void);

/* Where each step is logged as it happens (the caller's log); may be NULL */
typedef void (*RfxProbeLog)(const char* aLine);

static FARPROC
RfxProbeProc(const char* aName)
{
  static const wchar_t* kDlls[] = { L"kernelbase.dll", L"kernel32.dll", L"api-ms-win-core-memory-l1-1-2.dll",
                                    L"api-ms-win-core-memory-l1-1-1.dll", L"api-ms-win-core-memory-l1-1-0.dll" };
  for (size_t i = 0; i < sizeof(kDlls) / sizeof(kDlls[0]); i++) {
    HMODULE m = GetModuleHandleW(kDlls[i]);
    FARPROC p = m ? GetProcAddress(m, aName) : NULL;
    if (p) {
      return p;
    }
  }
  return NULL;
}

static void
RfxProbeAppend(char* aOut, size_t aLen, RfxProbeLog aLog, const char* aFormat, ...)
{
  char line[256];
  va_list ap;
  va_start(ap, aFormat);
  _vsnprintf(line, sizeof(line) - 1, aFormat, ap);
  line[sizeof(line) - 1] = 0;
  va_end(ap);
  if (aLog) {
    aLog(line);
  }
  size_t used = strlen(aOut);
  if (used + strlen(line) + 2 < aLen) {
    strcat(aOut, line);
    strcat(aOut, "\n");
  }
}

static int
RfxProbeIsExec(DWORD aProtect)
{
  return (aProtect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

/* Writes the stub at aWrite, then runs it at aExec (the same page, or the section's other
 * view). Returns 1 if it returned 42. */
static int
RfxProbeRun(const char* aWhich, unsigned char* aWrite, unsigned char* aExec, char* aOut, size_t aLen,
            RfxProbeLog aLog)
{
  static const unsigned char kStub[] = { 0x2A, 0x20, 0x70, 0x47 };   /* movs r0,#42 ; bx lr */
  RfxVirtualQuery query = (RfxVirtualQuery)RfxProbeProc("VirtualQuery");
  RfxFlushIC flush = (RfxFlushIC)RfxProbeProc("FlushInstructionCache");
  MEMORY_BASIC_INFORMATION mbi;
  if (aWrite) {
    memcpy(aWrite, kStub, sizeof(kStub));
  }
  if (flush) {
    flush(GetCurrentProcess(), aExec, sizeof(kStub));
  }
  if (!query || !query(aExec, &mbi, sizeof(mbi))) {
    RfxProbeAppend(aOut, aLen, aLog, "%s: VirtualQuery failed (err %lu), not calling", aWhich, GetLastError());
    return 0;
  }
  if (!RfxProbeIsExec(mbi.Protect)) {
    RfxProbeAppend(aOut, aLen, aLog, "%s: page protection 0x%lx is not executable, not calling", aWhich,
                   (unsigned long)mbi.Protect);
    return 0;
  }
  RfxProbeAppend(aOut, aLen, aLog, "%s: protection 0x%lx, calling the stub...", aWhich, (unsigned long)mbi.Protect);
  RfxStub fn = (RfxStub)((uintptr_t)aExec | 1);   /* Thumb */
  int r = fn();
  RfxProbeAppend(aOut, aLen, aLog, "%s: stub returned %d (%s)", aWhich, r, r == 42 ? "OK" : "WRONG");
  return r == 42;
}

/* Returns a bit mask of the methods that ran code: 1 A, 2 B, 4 C. aOut gets one line per step. */
static int
RfxExecProbe(char* aOut, size_t aLen, RfxProbeLog aLog)
{
  int ok = 0;
  aOut[0] = 0;
  RfxVirtualAlloc valloc = (RfxVirtualAlloc)RfxProbeProc("VirtualAlloc");
  RfxVirtualProtect vprotect = (RfxVirtualProtect)RfxProbeProc("VirtualProtect");
  RfxVirtualFree vfree = (RfxVirtualFree)RfxProbeProc("VirtualFree");
  RfxProbeAppend(aOut, aLen, aLog, "APIs: VirtualAlloc %s, VirtualProtect %s, FlushInstructionCache %s, "
                 "CreateFileMappingW %s, CreateFileMappingFromApp %s, MapViewOfFile %s, MapViewOfFileFromApp %s",
                 valloc ? "yes" : "no", vprotect ? "yes" : "no", RfxProbeProc("FlushInstructionCache") ? "yes" : "no",
                 RfxProbeProc("CreateFileMappingW") ? "yes" : "no", RfxProbeProc("CreateFileMappingFromApp") ? "yes" : "no",
                 RfxProbeProc("MapViewOfFile") ? "yes" : "no", RfxProbeProc("MapViewOfFileFromApp") ? "yes" : "no");

  /* A: RWX */
  if (valloc) {
    unsigned char* p = (unsigned char*)valloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!p) {
      RfxProbeAppend(aOut, aLen, aLog, "A rwx alloc: VirtualAlloc failed (err %lu)", GetLastError());
    } else {
      if (RfxProbeRun("A rwx alloc", p, p, aOut, aLen, aLog)) {
        ok |= 1;
      }
      if (vfree) {
        vfree(p, 0, MEM_RELEASE);
      }
    }
  }

  /* B: RW, then RX */
  if (valloc && vprotect) {
    unsigned char* p = (unsigned char*)valloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!p) {
      RfxProbeAppend(aOut, aLen, aLog, "B rw->rx: VirtualAlloc(RW) failed (err %lu)", GetLastError());
    } else {
      DWORD old = 0;
      static const unsigned char kStub[] = { 0x2A, 0x20, 0x70, 0x47 };
      memcpy(p, kStub, sizeof(kStub));
      if (!vprotect(p, 4096, PAGE_EXECUTE_READ, &old)) {
        RfxProbeAppend(aOut, aLen, aLog, "B rw->rx: VirtualProtect(RX) failed (err %lu)", GetLastError());
      } else if (RfxProbeRun("B rw->rx", NULL, p, aOut, aLen, aLog)) {
        ok |= 2;
      }
      if (vfree) {
        vfree(p, 0, MEM_RELEASE);
      }
    }
  }

  /* C: dual-mapped section */
  {
    RfxCreateMapping create = (RfxCreateMapping)RfxProbeProc("CreateFileMappingW");
    RfxCreateMappingFromApp createApp = (RfxCreateMappingFromApp)RfxProbeProc("CreateFileMappingFromApp");
    RfxMapView map = (RfxMapView)RfxProbeProc("MapViewOfFile");
    RfxMapViewFromApp mapApp = (RfxMapViewFromApp)RfxProbeProc("MapViewOfFileFromApp");
    RfxUnmapView unmap = (RfxUnmapView)RfxProbeProc("UnmapViewOfFile");
    HANDLE section = NULL;
    if (create) {
      section = create(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, 4096, NULL);
      if (!section) {
        RfxProbeAppend(aOut, aLen, aLog, "C dual map: CreateFileMappingW(RWX) failed (err %lu)", GetLastError());
      }
    }
    if (!section && createApp) {
      section = createApp(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 4096, NULL);
      if (!section) {
        RfxProbeAppend(aOut, aLen, aLog, "C dual map: CreateFileMappingFromApp(RWX) failed (err %lu)", GetLastError());
      }
    }
    if (section) {
      unsigned char* w = NULL;
      unsigned char* x = NULL;
      if (map) {
        w = (unsigned char*)map(section, FILE_MAP_WRITE, 0, 0, 4096);
        x = (unsigned char*)map(section, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, 4096);
      } else if (mapApp) {
        w = (unsigned char*)mapApp(section, FILE_MAP_WRITE, 0, 4096);
        x = (unsigned char*)mapApp(section, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 4096);
      }
      if (!w || !x) {
        RfxProbeAppend(aOut, aLen, aLog, "C dual map: map views failed (write %s, exec %s, err %lu)",
                       w ? "ok" : "no", x ? "ok" : "no", GetLastError());
      } else if (RfxProbeRun("C dual map", w, x, aOut, aLen, aLog)) {
        ok |= 4;
      }
      if (unmap) {
        if (w) unmap(w);
        if (x) unmap(x);
      }
      CloseHandle(section);
    } else if (!create && !createApp) {
      RfxProbeAppend(aOut, aLen, aLog, "C dual map: no CreateFileMapping API");
    }
  }
  RfxProbeAppend(aOut, aLen, aLog, "result: %s (A %s, B %s, C %s)", ok ? "GO" : "NO-GO",
                 (ok & 1) ? "ok" : "no", (ok & 2) ? "ok" : "no", (ok & 4) ? "ok" : "no");
  return ok;
}

#endif
