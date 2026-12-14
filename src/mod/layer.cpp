// Lost Planet 3 VR - game layer (32-bit d3d9.dll proxy): renders both eyes, maps the controllers to a gamepad.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define INITGUID
#include <windows.h>
#include <d3d9.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <map>
#include <string>
#include <vector>
#include <MinHook.h>
#include "shared.h"

static wchar_t gDir[MAX_PATH];
static FILE* gLog;
static void Log(const char* f, ...) {
  if (!gLog) return;
  va_list a; va_start(a, f);
  SYSTEMTIME t; GetLocalTime(&t);
  fprintf(gLog, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  vfprintf(gLog, f, a); fputc('\n', gLog); fflush(gLog);
  va_end(a);
}
static std::wstring InDir(const wchar_t* n) { return std::wstring(gDir) + n; }
static std::wstring DataDir() { wchar_t b[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); std::wstring d = (n && n < MAX_PATH) ? std::wstring(b) + L"\\LP3VR\\" : std::wstring(gDir); CreateDirectoryW(d.c_str(), nullptr); return d; }
static std::wstring InData(const wchar_t* n) { return DataDir() + n; }
static bool Exists(const wchar_t* n) { return GetFileAttributesW(InDir(n).c_str()) != INVALID_FILE_ATTRIBUTES; }

struct Prefs { std::string perspective = "first", locomotion = "smooth", stance = "seated", bindingsMode = "auto"; bool snapTurn = false, vignette = false; } gPrefs;
static std::string JStr(const std::string& s, const char* k, const std::string& def) {
  auto p = s.find(std::string("\"") + k + "\""); if (p == std::string::npos) return def;
  p = s.find(':', p); if (p == std::string::npos) return def;
  auto q = s.find('"', p); auto e = s.find('"', q + 1); if (q == std::string::npos || e == std::string::npos) return def;
  return s.substr(q + 1, e - q - 1);
}
static bool JBool(const std::string& s, const char* k, bool def) {
  auto p = s.find(std::string("\"") + k + "\""); if (p == std::string::npos) return def;
  p = s.find(':', p); if (p == std::string::npos) return def;
  return s.compare(s.find_first_not_of(" \t\r\n", p + 1), 4, "true") == 0;
}
static void LoadPrefs() {
  FILE* f = _wfopen(InDir(L"plunge-prefs.json").c_str(), L"rb");
  if (!f) { Log("prefs: plunge-prefs.json not found, using defaults"); return; }
  std::string s; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f);
  gPrefs.perspective = JStr(s, "perspective", gPrefs.perspective);
  gPrefs.locomotion = JStr(s, "locomotion", gPrefs.locomotion);
  gPrefs.stance = JStr(s, "stance", gPrefs.stance);
  gPrefs.bindingsMode = JStr(s, "bindingsMode", gPrefs.bindingsMode);
  gPrefs.snapTurn = JBool(s, "snapTurn", false);
  gPrefs.vignette = JBool(s, "vignette", false);
  Log("prefs: perspective=%s locomotion=%s stance=%s snapTurn=%d vignette=%d bindings=%s", gPrefs.perspective.c_str(), gPrefs.locomotion.c_str(), gPrefs.stance.c_str(), gPrefs.snapTurn, gPrefs.vignette, gPrefs.bindingsMode.c_str());
}

static HMODULE gReal;
static HMODULE Real() {
  if (!gReal) { wchar_t p[MAX_PATH]; GetSystemDirectoryW(p, MAX_PATH); wcscat(p, L"\\d3d9.dll"); gReal = LoadLibraryW(p); }
  return gReal;
}
template <class T> static T RealFn(const char* n) { return (T)GetProcAddress(Real(), n); }
extern "C" {
int WINAPI D3DPERF_BeginEvent(D3DCOLOR c, LPCWSTR n) { static auto f = RealFn<int(WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_BeginEvent"); return f ? f(c, n) : 0; }
int WINAPI D3DPERF_EndEvent() { static auto f = RealFn<int(WINAPI*)()>("D3DPERF_EndEvent"); return f ? f() : 0; }
void WINAPI D3DPERF_SetMarker(D3DCOLOR c, LPCWSTR n) { static auto f = RealFn<void(WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_SetMarker"); if (f) f(c, n); }
void WINAPI D3DPERF_SetRegion(D3DCOLOR c, LPCWSTR n) { static auto f = RealFn<void(WINAPI*)(D3DCOLOR, LPCWSTR)>("D3DPERF_SetRegion"); if (f) f(c, n); }
BOOL WINAPI D3DPERF_QueryRepeatFrame() { static auto f = RealFn<BOOL(WINAPI*)()>("D3DPERF_QueryRepeatFrame"); return f ? f() : FALSE; }
void WINAPI D3DPERF_SetOptions(DWORD o) { static auto f = RealFn<void(WINAPI*)(DWORD)>("D3DPERF_SetOptions"); if (f) f(o); }
DWORD WINAPI D3DPERF_GetStatus() { static auto f = RealFn<DWORD(WINAPI*)()>("D3DPERF_GetStatus"); return f ? f() : 0; }
}

static Shared* S;
static void* gBase;
static HANDLE gHostProc;
static void OpenShared() {
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, LP3VR_MAP_SIZE, LP3VR_MAP_NAME);
  if (!m) { Log("mapping failed %lu", GetLastError()); return; }
  gBase = MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, 0);
  S = (Shared*)gBase;
  if (!S) { Log("map view failed %lu (the game may be short of address space)", GetLastError()); return; }
  S->gamePid = GetCurrentProcessId();
  S->mode = MODE_SCREEN;
  S->ammoMag = -1; S->laserDist = 0;
  S->xhLower = 0.012f; S->xhScale = 0.8f; S->yawComp = 1.f; S->yawPred = 1.f; S->monoTurnDeg = 20.f; S->monoStrafe = 0.35f;  S->sharpen = 1.0f;  S->screenSharpen = 0.35f; S->eyeFsr = 1;
  { float sv = -1.f; if (FILE* fsh = _wfopen(InDir(L"lp3vr-sharpen.txt").c_str(), L"r")) { if (fscanf(fsh, "%f", &sv) != 1) sv = -1.f; fclose(fsh); } if (sv >= 0.f && sv <= 1.25f) { S->sharpen = sv; Log("sharpening from lp3vr-sharpen.txt: %.2f", sv); } }
  S->latest[0] = S->latest[1] = 0xffffffff;
  S->reading[0] = S->reading[1] = 0xffffffff;
  Log("shared memory ready");
}
static void StartHost() {
  std::wstring exe = InDir(L"lp3vr-host.exe");
  wchar_t cmd[512]; swprintf(cmd, 512, L"\"%s\" --parent=%lu", exe.c_str(), GetCurrentProcessId());
  STARTUPINFOW si{ sizeof si }; PROCESS_INFORMATION pi{};
  if (CreateProcessW(exe.c_str(), cmd, 0, 0, FALSE, 0, 0, gDir, &si, &pi)) { gHostProc = pi.hProcess; CloseHandle(pi.hThread); Log("VR host started pid %lu", pi.dwProcessId); }
  else Log("VR host failed to start: %lu", GetLastError());
}

static bool Readable(const void* p, size_t n) {
  static uintptr_t lo, hi;
  uintptr_t a = (uintptr_t)p;
  if (a < 0x10000 || a + n < a) return false;
  if (a >= lo && a + n <= hi) return true;
  MEMORY_BASIC_INFORMATION m;
  if (!VirtualQuery(p, &m, sizeof m) || m.State != MEM_COMMIT) return false;
  if (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
  lo = (uintptr_t)m.BaseAddress; hi = lo + m.RegionSize;
  return a + n <= hi;
}
template <class T> static bool Rd(const void* p, T& out) { SIZE_T got = 0; return ReadProcessMemory(GetCurrentProcess(), p, &out, sizeof(T), &got) && got == sizeof(T); }

struct TArr { uint8_t** data; int num, max; };
static TArr* gNames; static TArr* gObjects;
static int gNameStr = -1;
static int oIndex = -1, oClass = -1, oName = -1, oOuter = -1, oFunc = -1, oPropOff = -1;
static bool gReflectOk;
static uint8_t* gModBase; static uint32_t gModSize;

static const char* NameStr(int idx) {
  if (!gNames || idx < 0 || idx >= gNames->num) return "";
  uint8_t* e = nullptr; if (!Rd(gNames->data + idx, e)) return "";
  if (!Readable(e, 0x40)) return "";
  return (const char*)(e + gNameStr);
}
static uint8_t* Obj(int i) { uint8_t* o = nullptr; Rd(gObjects->data + i, o); return o; }
static const char* ObjName(uint8_t* o) { int n; return Rd(o + oName, n) ? NameStr(n) : ""; }
static uint8_t* ObjClass(uint8_t* o) { uint8_t* c = nullptr; Rd(o + oClass, c); return c; }
static uint8_t* ObjOuter(uint8_t* o) { uint8_t* c = nullptr; Rd(o + oOuter, c); return c; }
static std::string ObjPath(uint8_t* o) {
  std::string s;
  for (int d = 0; o && d < 8; d++, o = ObjOuter(o)) { std::string n = ObjName(o); s = s.empty() ? n : n + "." + s; }
  return s;
}

static bool FindNames() {
  IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)gModBase;
  IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(gModBase + dos->e_lfanew);
  IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
  for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
    if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
    uint8_t* a = gModBase + sec->VirtualAddress; uint32_t n = sec->Misc.VirtualSize;
    for (uint32_t off = 0; off + sizeof(TArr) <= n; off += 4) {
      TArr* t = (TArr*)(a + off);
      if (!gNames && t->num > 5000 && t->num <= t->max && t->max < 5000000 && Readable(t->data, 16)) {
        uint8_t* e0 = nullptr, *e1 = nullptr; Rd(t->data, e0); Rd(t->data + 1, e1);
        if (e0 && e1 && Readable(e0, 0x30) && Readable(e1, 0x30)) {
          for (int k = 0; k < 0x20; k++) if (!memcmp(e0 + k, "None", 5) && !memcmp(e1 + k, "ByteProperty", 13)) { gNames = t; gNameStr = k; Log("GNames at +0x%x, %d names, text at +0x%x", (int)((uint8_t*)t - gModBase), t->num, k); break; }
        }
      }
      if (!gObjects && t->num > 20000 && t->num <= t->max && t->max < 5000000 && Readable(t->data, 4 * 4000)) {
        for (int k = 0; k < 0x60; k += 4) {
          int good = 0, total = 0;
          for (int s = 1; s < 4000 && s < t->num; s += 97) {
            uint8_t* o = nullptr; Rd(t->data + s, o); if (!o) continue; total++;
            int v; if (Rd(o + k, v) && v == s) good++;
          }
          if (total > 20 && good == total) { gObjects = t; oIndex = k; Log("GObjects at +0x%x, %d objects, Index at +0x%x", (int)((uint8_t*)t - gModBase), t->num, k); break; }
        }
      }
    }
  }
  return gNames && gObjects;
}

static bool FindLayout() {
  uint8_t* sample = Obj(2000); if (!sample) sample = Obj(2001);
  for (int k = 0; k < 0x60; k += 4) {
    uint8_t* c, *cc, *ccc;
    if (Rd(sample + k, c) && Rd(c + k, cc) && Rd(cc + k, ccc) && cc == ccc && cc != sample && Readable(cc, 0x60) && k != oIndex) { oClass = k; break; }
  }
  if (oClass < 0) { Log("Class offset not found"); return false; }
  uint8_t* clsCls = ObjClass(ObjClass(sample));
  for (int k = 0; k < 0x60; k += 4) {
    int n; if (Rd(clsCls + k, n) && n > 0 && n < gNames->num && !strcmp(NameStr(n), "Class")) { oName = k; break; }
  }
  if (oName < 0) { Log("Name offset not found"); return false; }
  for (int k = 0; k < 0x60; k += 4) {
    uint8_t* p; int n;
    if (Rd(clsCls + k, p) && p && Readable(p, 0x60) && Rd(p + oName, n) && n > 0 && n < gNames->num && !strcmp(NameStr(n), "Core")) { oOuter = k; break; }
  }
  if (oOuter < 0) { Log("Outer offset not found"); return false; }
  Log("UObject layout: Index +0x%x Class +0x%x Name +0x%x Outer +0x%x", oIndex, oClass, oName, oOuter);

  uint8_t* px = nullptr, *py = nullptr, *pz = nullptr;
  for (int i = 0; i < gObjects->num; i++) {
    uint8_t* o = Obj(i); if (!o) continue;
    uint8_t* u = ObjOuter(o); if (!u || strcmp(ObjName(u), "Vector")) continue;
    const char* n = ObjName(o);
    if (!strcmp(n, "X")) px = o; else if (!strcmp(n, "Y")) py = o; else if (!strcmp(n, "Z")) pz = o;
    if (px && py && pz) break;
  }
  if (px && py && pz) for (int k = 0x30; k < 0x90; k += 4) {
    int a, b, c; if (Rd(px + k, a) && Rd(py + k, b) && Rd(pz + k, c) && a == 0 && b == 4 && c == 8) { oPropOff = k; break; }
  }
  Log("UProperty.Offset +0x%x", oPropOff);

  return oClass >= 0 && oName >= 0 && oOuter >= 0;
}

static void DumpReflection() {
  FILE* f = _wfopen(InData(L"lp3vr-dump.txt").c_str(), L"w");
  if (!f) return;
  int cnt = 0;
  for (int i = 0; i < gObjects->num; i++) {
    uint8_t* o = Obj(i); if (!o) continue;
    uint8_t* c = ObjClass(o); if (!c) continue;
    const char* cn = ObjName(c);
    bool isProp = strstr(cn, "Property") != nullptr;
    if (!strcmp(cn, "Class") || !strcmp(cn, "Function") || !strcmp(cn, "ScriptStruct") || !strcmp(cn, "State") || isProp) {
      std::string p = ObjPath(o);
      if (p.rfind("Core.", 0) == 0 && !isProp) { }
      if (isProp) { int off = -1; if (oPropOff >= 0) Rd(o + oPropOff, off); fprintf(f, "%s %s @0x%x\n", cn, p.c_str(), off); }
      else fprintf(f, "%s %s\n", cn, p.c_str());
      cnt++;
    }
  }
  fclose(f);
  Log("reflection dump: %d entries", cnt);
}

static int gScanTries;
static void TryReflection() {
  if (gReflectOk || gScanTries > 40) return;
  gScanTries++;
  if (!gNames || !gObjects) { if (!FindNames()) return; }
  if (gObjects->num < 20000) return;
  if (!FindLayout()) { Log("layout attempt %d failed", gScanTries); return; }
  gReflectOk = true;
  if (Exists(L"lp3vr-dump.enable")) DumpReflection();
}

static volatile bool gSnapFrame;
static volatile float gAspect = 16.f / 9.f;
static const float kSideBand = 1.4f;
static float SideBand() { float a = gAspect; return a < kSideBand ? (a > 1.f ? a : 1.f) : kSideBand; }
typedef BOOL(WINAPI* QPCFn)(LARGE_INTEGER*); static QPCFn gRealQPC = QueryPerformanceCounter;
static BOOL RealQPC(LARGE_INTEGER* c) { return gRealQPC(c); }
static double Now() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; RealQPC(&c); return c.QuadPart * 1000.0 / f.QuadPart; }
static volatile DWORD gGameTid, gPresentTid; static volatile int gSyncPhase; static volatile bool gSyncFresh, gSyncActive;
static BOOL WINAPI HkQPC(LARGE_INTEGER* c) {
  BOOL r = gRealQPC(c);
  if (r && gSyncActive && GetCurrentThreadId() == gGameTid) {
    static LONGLONG lastV, frameReal, frameV, oneMs; if (!oneMs) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); oneMs = f.QuadPart / 1000; }
    LONGLONG real = c->QuadPart, v;
    if (gSyncFresh) { gSyncFresh = false; v = gSyncPhase == 0 ? real : lastV + oneMs; if (v <= lastV) v = lastV + 1; frameReal = real; frameV = v; }
    else { v = frameV + (real - frameReal) / 16; if (v < lastV) v = lastV; }
    lastV = v; c->QuadPart = v;
  }
  return r;
}
static double gMsStretch, gMsRead, gMsCopy, gMsPresent, gMsFrame, gLastFrame; static uint32_t gMsN;
static IDirect3DSurface9* gRT;
enum { CAP_ISSUED = 1, CAP_COPYING = 2 };
static volatile bool gMenuShown; static volatile bool gScenePointer;
struct CapSlot { IDirect3DSurface9* sys; IDirect3DQuery9* q; int state; uint32_t eye; bool flat, video, menu, gpu; VrPose pose; VrFov src; uint32_t dst; int yaw; uint32_t step; };
static uint32_t gPubSlot[2], gPubStep[2];
static void NotePair(uint32_t eye, uint32_t slot, uint32_t step) { if (!step || !S) return; gPubSlot[eye] = slot; gPubStep[eye] = step;
  if (gPubStep[1 - eye] == step) { S->pairSlotOld[0] = S->pairSlot[0]; S->pairSlotOld[1] = S->pairSlot[1]; S->pairStepOld = S->pairStep; MemoryBarrier();
    S->pairSlot[0] = gPubSlot[0]; S->pairSlot[1] = gPubSlot[1]; MemoryBarrier(); S->pairStep = step; } }
static uint32_t gCapStep;
static IDirect3DTexture9* gShTex[2][LP3VR_SLOTS]; static IDirect3DSurface9* gShSurf[2][LP3VR_SLOTS]; static bool gGpuPath; static uint32_t gGpuGen; static volatile bool gGpuWant = true; static uint32_t gGpuFrames, gMemFrames;
static void FreeShared() { for (int e = 0; e < 2; e++) for (uint32_t s = 0; s < LP3VR_SLOTS; s++) { if (gShSurf[e][s]) gShSurf[e][s]->Release(); if (gShTex[e][s]) gShTex[e][s]->Release(); gShSurf[e][s] = nullptr; gShTex[e][s] = nullptr; } gGpuPath = false; }
static const int kCapSlots = 4;
static CapSlot gCap[kCapSlots];
static int gCapHead, gCapPending;
static uint32_t gBlocked;
static UINT gCapW, gCapH;
static uint32_t gFrameSeq;
static bool gLoggedCap;
static double gMsWorker;
static HANDLE gJobEvent, gDoneEvent;
static const uint8_t* volatile gJobSrc; static uint8_t* volatile gJobDst; static volatile int gJobPitch; static volatile UINT gJobW, gJobH;
static DWORD WINAPI CopyThread(void*) {
  for (;;) {
    WaitForSingleObject(gJobEvent, INFINITE);
    double t = Now();
    for (UINT y = 0; y < gJobH; y++) memcpy(gJobDst + y * gJobW * 4, gJobSrc + y * gJobPitch, gJobW * 4);
    gMsWorker += Now() - t;
    SetEvent(gDoneEvent);
  }
}
static bool PumpOldest(bool wait) {
  if (!gCapPending) return false;
  CapSlot& c = gCap[(gCapHead - gCapPending + kCapSlots) % kCapSlots];
  double t = Now();
  if (c.state == CAP_ISSUED) {
    if (c.q) {
      HRESULT hq;
      while ((hq = c.q->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE) { if (!wait) return false; Sleep(0); }
    }
    if (c.gpu) {
      FrameMeta& m = S->meta[c.eye][c.dst];
      m.w = gCapW; m.h = gCapH; m.flat = c.flat ? (c.video ? 2u : (c.menu ? 3u : 1u)) : 0u; m.pose = c.pose; m.src = c.src; m.yaw = c.yaw; m.step = c.step; m.gpu = gGpuGen; m.seq = ++gFrameSeq; { LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); RealQPC(&qc); m.us = (uint32_t)(uint64_t)((double)qc.QuadPart * 1000000.0 / (double)qf.QuadPart); }
      MemoryBarrier(); S->latest[c.eye] = c.dst;
      NotePair(c.eye, c.dst, c.step);
      c.state = 0; gCapPending--; gMsCopy += Now() - t; gGpuFrames++; return true;
    }
    D3DLOCKED_RECT lr;
    if (FAILED(c.sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) return false;
    uint32_t cur = S->latest[c.eye], rd = S->reading[c.eye], slot = 0;
    for (; slot < LP3VR_SLOTS; slot++) if (slot != cur && slot != rd) break;
    c.dst = slot;
    gJobSrc = (const uint8_t*)lr.pBits; gJobPitch = lr.Pitch; gJobDst = FramePixels(gBase, c.eye, slot); gJobW = gCapW; gJobH = gCapH;
    c.state = CAP_COPYING;
    MemoryBarrier();
    SetEvent(gJobEvent);
    gMsCopy += Now() - t;
    if (!wait) return false;
  }
  if (WaitForSingleObject(gDoneEvent, wait ? INFINITE : 0) != WAIT_OBJECT_0) return false;
  c.sys->UnlockRect();
  FrameMeta& m = S->meta[c.eye][c.dst];
  m.w = gCapW; m.h = gCapH; m.flat = c.flat ? (c.video ? 2u : (c.menu ? 3u : 1u)) : 0u; m.pose = c.pose; m.src = c.src; m.yaw = c.yaw; m.step = c.step; m.gpu = 0; m.seq = ++gFrameSeq; { LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); RealQPC(&qc); m.us = (uint32_t)(uint64_t)((double)qc.QuadPart * 1000000.0 / (double)qf.QuadPart); }
  MemoryBarrier();
  S->latest[c.eye] = c.dst; gMemFrames++;
  NotePair(c.eye, c.dst, c.step);
  if (gSnapFrame && c.flat) {
    gSnapFrame = false;
    FILE* sf = _wfopen(InData(L"frame.bmp").c_str(), L"wb");
    if (sf) {
      int cw = gCapW < 900 ? gCapW : 900, ch = gCapH < 900 ? gCapH : 900, x0 = (gCapW - cw) / 2, y0 = (gCapH - ch) / 2;
      uint32_t img = cw * ch * 4, fsize = 54 + img; uint8_t hdr[54] = { 0x42, 0x4D };
      memcpy(hdr + 2, &fsize, 4); uint32_t off = 54, dib = 40; int bh = -ch; uint16_t pl = 1, bpp = 32; memcpy(hdr + 10, &off, 4); memcpy(hdr + 14, &dib, 4); memcpy(hdr + 18, &cw, 4); memcpy(hdr + 22, &bh, 4); memcpy(hdr + 26, &pl, 2); memcpy(hdr + 28, &bpp, 2); memcpy(hdr + 34, &img, 4);
      fwrite(hdr, 1, 54, sf);
      const uint8_t* src = FramePixels(gBase, c.eye, c.dst);
      for (int y = 0; y < ch; y++) fwrite(src + (size_t)(y + y0) * gCapW * 4 + x0 * 4, 4, cw, sf);
      fclose(sf); Log("frame saved, %dx%d from %ux%u", cw, ch, gCapW, gCapH);
    }
  }
  c.state = 0;
  gCapPending--;
  gMsCopy += Now() - t;
  return true;
}
static void DrainCaptures() { while (gCapPending) { CapSlot& o = gCap[(gCapHead - gCapPending + kCapSlots) % kCapSlots]; if (!o.sys) { gCapPending = 0; break; } if (!PumpOldest(true)) { gCapPending--; } } }
struct CapSet { bool used; UINT w, h; IDirect3DSurface9* rt; CapSlot cap[kCapSlots]; IDirect3DTexture9* tex[2][LP3VR_SLOTS]; IDirect3DSurface9* surf[2][LP3VR_SLOTS]; uint32_t hs[2][LP3VR_SLOTS]; uint32_t gen; bool gpu; };
static CapSet gKeptA[2]; static DWORD gKeptUse[2]; static int gKeptI;
#define gKept gKeptA[gKeptI]
static CapSet gKeptDummy; static uint32_t gCurHs[2][LP3VR_SLOTS]; static uint32_t gGenCounter;
static void ReleaseSet(CapSet& k) {
  if (!k.used) return; if (k.rt) k.rt->Release();
  for (auto& c : k.cap) { if (c.sys) c.sys->Release(); if (c.q) c.q->Release(); }
  for (int e = 0; e < 2; e++) for (uint32_t s = 0; s < LP3VR_SLOTS; s++) { if (k.surf[e][s]) k.surf[e][s]->Release(); if (k.tex[e][s]) k.tex[e][s]->Release(); }
  k = CapSet{};
}
static void SwapWithKept() {
  CapSet cur{}; cur.used = gCapW > 0; cur.w = gCapW; cur.h = gCapH; cur.rt = gRT; memcpy(cur.cap, gCap, sizeof gCap); memcpy(cur.tex, gShTex, sizeof gShTex); memcpy(cur.surf, gShSurf, sizeof gShSurf); memcpy(cur.hs, gCurHs, sizeof gCurHs); cur.gen = gGpuGen; cur.gpu = gGpuPath;
  CapSet k = gKept; gKept = cur;
  gRT = k.rt; memcpy(gCap, k.cap, sizeof gCap); memcpy(gShTex, k.tex, sizeof gShTex); memcpy(gShSurf, k.surf, sizeof gShSurf); memcpy(gCurHs, k.hs, sizeof gCurHs); gGpuGen = k.gen; gGpuPath = k.gpu;
  gCapW = k.used ? k.w : 0; gCapH = k.used ? k.h : 0; gCapHead = gCapPending = 0; for (auto& c : gCap) c.state = 0;
}
static void FreeCapture() {
  DrainCaptures();
  if (gRT) { gRT->Release(); gRT = nullptr; }
  FreeShared();
  for (auto& c : gCap) { if (c.sys) { c.sys->Release(); c.sys = nullptr; } if (c.q) { c.q->Release(); c.q = nullptr; } c.state = 0; }
  gCapW = gCapH = 0; gCapHead = gCapPending = 0;
}
static void FreeAllCaptures() { FreeCapture(); ReleaseSet(gKeptA[0]); ReleaseSet(gKeptA[1]); }
static UINT gFilmW, gFilmH;
static void FindFilmSize() {
  wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); std::wstring dir(exe); for (int i = 0; i < 3; i++) dir = dir.substr(0, dir.find_last_of(L"\\/"));
  dir += L"\\LostPlanetGame\\MoviesPC\\";
  std::map<uint64_t, int> count; WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW((dir + L"*.bik").c_str(), &fd);
  if (fh != INVALID_HANDLE_VALUE) { do { FILE* f = _wfopen((dir + fd.cFileName).c_str(), L"rb"); if (!f) continue; uint32_t hd[7] = {}; size_t n = fread(hd, 4, 7, f); fclose(f);
      if (n == 7 && (hd[0] & 0xffffff) == 0x4b4942 && hd[5] >= 1280 && hd[6] >= 720 && hd[5] <= LP3VR_FLATMAX && hd[6] <= LP3VR_FLATMAX) count[((uint64_t)hd[5] << 32) | hd[6]]++; } while (FindNextFileW(fh, &fd)); FindClose(fh); }
  int best = 0; for (auto& c : count) if (c.second > best) { best = c.second; gFilmW = (UINT)(c.first >> 32); gFilmH = (UINT)c.first; }
  Log("films: %ux%u (%d files of that size)", gFilmW, gFilmH, best);
}
static void CaptureFrame(IDirect3DDevice9* dev, uint32_t eye, bool flat, const VrPose& pose, const VrFov& src, int yaw = 0, bool video = false) {
  if (!S) return;
  IDirect3DSurface9* bb = nullptr;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
  D3DSURFACE_DESC d; bb->GetDesc(&d);
  gAspect = (float)d.Width / (float)d.Height;
  RECT srcRc{ 0, 0, (LONG)d.Width, (LONG)d.Height };
  UINT w, h;
  if (!flat) {
    UINT side = d.Width < d.Height ? d.Width : d.Height;
    UINT band = (UINT)(side * SideBand()) & ~1u;
    srcRc.left = (d.Width - band) / 2; srcRc.right = srcRc.left + band; srcRc.top = (d.Height - side) / 2; srcRc.bottom = srcRc.top + side;
    float k = 1.f; if (band > LP3VR_MAXW) k = (float)LP3VR_MAXW / band; if (side * k > LP3VR_MAXH) k = (float)LP3VR_MAXH / side;
    w = (UINT)(band * k); h = (UINT)(side * k);
  } else if (video && gFilmW && d.Width >= gFilmW && d.Height >= gFilmH && fabsf(gAspect - 16.f / 9.f) < 0.02f) {
    w = gFilmW; h = gFilmH;
  } else {
    float k = 1.f; if (d.Width > LP3VR_FLATMAX) k = (float)LP3VR_FLATMAX / d.Width; if (d.Height * k > LP3VR_FLATMAX) k = (float)LP3VR_FLATMAX / d.Height;
    w = (UINT)(d.Width * k); h = (UINT)(d.Height * k);
  }
  if (w != gCapW || h != gCapH) {
    DrainCaptures();
    { int f = -1; for (int q = 0; q < 2; q++) if (gKeptA[q].used && gKeptA[q].w == w && gKeptA[q].h == h) f = q; if (f >= 0) gKeptI = f; else gKeptI = !gKeptA[0].used ? 0 : (!gKeptA[1].used ? 1 : (gKeptUse[0] <= gKeptUse[1] ? 0 : 1)); }
    gKeptUse[gKeptI] = GetTickCount();
    if (gKept.used && gKept.w == w && gKept.h == h && !S->gpuFail) {
      SwapWithKept();
      if (gGpuPath) { memcpy(S->gpuHandle, gCurHs, sizeof gCurHs); MemoryBarrier(); S->gpuGen = gGpuGen; }
      static int lg; if (lg++ < 20) Log("capture %ux%u: the kept surfaces are used again (round %u)", w, h, gGpuGen);
    } else {
    if (gKept.used) ReleaseSet(gKept);
    if (gCapW > 0) SwapWithKept();
    if (!gJobEvent) { gJobEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr); gDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr); CreateThread(nullptr, 0, CopyThread, nullptr, 0, nullptr); }
    bool ok = SUCCEEDED(dev->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &gRT, nullptr));
    for (auto& c : gCap) { ok = ok && SUCCEEDED(dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &c.sys, nullptr)); if (ok && FAILED(dev->CreateQuery(D3DQUERYTYPE_EVENT, &c.q))) Log("no finish query available: will wait on the card"); }
    if (!ok) { Log("capture surfaces failed"); FreeCapture(); bb->Release(); return; }
    gCapW = w; gCapH = h;
    Log("capture %ux%u from backbuffer fmt %d ms %d", w, h, (int)d.Format, (int)d.MultiSampleType);
    if (!S->gpuFail && !Exists(L"lp3vr-gpu.off")) {
      bool g = true; uint32_t hs[2][LP3VR_SLOTS] = {};
      for (int e = 0; e < 2 && g; e++) for (uint32_t s = 0; s < LP3VR_SLOTS && g; s++) { HANDLE sh = nullptr;
        g = SUCCEEDED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &gShTex[e][s], &sh)) && sh && SUCCEEDED(gShTex[e][s]->GetSurfaceLevel(0, &gShSurf[e][s]));
        hs[e][s] = (uint32_t)(uintptr_t)sh; }
      if (g) { memcpy(S->gpuHandle, hs, sizeof hs); memcpy(gCurHs, hs, sizeof hs); MemoryBarrier(); if (!++gGenCounter) gGenCounter = 1; gGpuGen = gGenCounter; S->gpuGen = gGpuGen; gGpuPath = true; Log("frame hand-off on the graphics card, round %u", gGpuGen); }
      else { FreeShared(); Log("shared textures not available: frames go through memory"); }
    }
    }
  }
  double t0 = Now();
  if (gGpuPath && gGpuWant && !S->gpuFail && !gSnapFrame) {
    for (;;) { bool busy = false; for (int k = 0; k < gCapPending; k++) if (gCap[(gCapHead - gCapPending + k + kCapSlots) % kCapSlots].eye == eye) busy = true; if (!busy) break; PumpOldest(true); }
    if (gCapPending == kCapSlots) { gBlocked++; PumpOldest(true); }
    uint32_t cur = S->latest[eye], rd = S->reading[eye], slot = 0, pr = (!flat && gCapStep && S->pairStep) ? S->pairSlot[eye] : 0xffffffffu;
    uint32_t pr2 = (!flat && gCapStep && S->pairStepOld && (int32_t)(S->pairStepOld - S->pairTaken) > 0) ? S->pairSlotOld[eye] : 0xffffffffu;
    for (; slot < LP3VR_SLOTS; slot++) if (slot != cur && slot != rd && slot != pr && slot != pr2) break;
    if (slot >= LP3VR_SLOTS) { bb->Release(); return; }
    HRESULT hg = dev->StretchRect(bb, &srcRc, gShSurf[eye][slot], nullptr, D3DTEXF_LINEAR);
    bb->Release(); gMsStretch += Now() - t0;
    if (FAILED(hg)) { if (!gLoggedCap) { gLoggedCap = true; Log("StretchRect to shared texture failed 0x%08lx", hg); } return; }
    CapSlot& c = gCap[gCapHead];
    c.eye = eye; c.flat = flat; c.video = video; c.menu = flat && !video && gMenuShown; c.pose = pose; c.src = src; c.yaw = yaw; c.step = flat ? 0 : gCapStep; c.gpu = true; c.dst = slot;
    c.state = CAP_ISSUED; if (c.q) c.q->Issue(D3DISSUE_END);
    gCapHead = (gCapHead + 1) % kCapSlots; gCapPending++;
    while (gCapPending && PumpOldest(false)) {}
    return;
  }
  HRESULT hr = dev->StretchRect(bb, &srcRc, gRT, nullptr, D3DTEXF_LINEAR);
  bb->Release();
  double t1 = Now(); gMsStretch += t1 - t0;
  if (FAILED(hr)) { if (!gLoggedCap) { gLoggedCap = true; Log("StretchRect failed 0x%08lx", hr); } return; }
  if (gCapPending == kCapSlots) { gBlocked++; PumpOldest(true); }
  CapSlot& c = gCap[gCapHead];
  if (FAILED(dev->GetRenderTargetData(gRT, c.sys))) return;
  gMsRead += Now() - t1;
  c.eye = eye; c.flat = flat; c.video = video; c.menu = flat && !video && gMenuShown; c.pose = pose; c.src = src; c.yaw = yaw; c.step = flat ? 0 : gCapStep; c.gpu = false;
  c.state = CAP_ISSUED; if (c.q) c.q->Issue(D3DISSUE_END);
  gCapHead = (gCapHead + 1) % kCapSlots; gCapPending++;
  while (gCapPending && PumpOldest(false)) {}
}
static volatile bool gCropEnabled = true;
static int gBigSide, gBigW;
static double gMsPace;
#include "vrgame.inl"

static HWND gBigWnd;
typedef BOOL(WINAPI* GCR)(HWND, LPRECT); static GCR oGCR;
static void BigWindow(HWND h);
static volatile LONG gVpMaxW, gVpMaxH;

typedef HRESULT(WINAPI* PresentFn)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT(WINAPI* SCPresentFn)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
typedef HRESULT(WINAPI* ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT(WINAPI* CreateDeviceFn)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
static PresentFn oPresent; static SCPresentFn oSCPresent; static ResetFn oReset; static CreateDeviceFn oCreateDevice;
static HWND gHwnd;
static uint32_t gFrames; static IDirect3DDevice9* gDev; static DWORD gFpsT; static uint32_t gFpsN;

typedef HRESULT(WINAPI* SRSFn)(IDirect3DDevice9*, D3DRENDERSTATETYPE, DWORD);
typedef HRESULT(WINAPI* SSRFn)(IDirect3DDevice9*, const RECT*);
typedef HRESULT(WINAPI* SRTFn)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
static SRSFn oSRS; static SSRFn oSSR; static SRTFn oSRT;
static DWORD gEngScissorOn; static RECT gEngScissor; static bool gEngRectSet;
static UINT gRTW, gRTH; static uint32_t gCropSets;
static void ApplyCrop(IDirect3DDevice9* d) {
  if (!oSRS || !oSSR) return;
  bool crop = gCropEnabled && S && S->mode == MODE_STEREO && gAspect > 1.2f && gRTW && gRTH && fabsf((float)gRTW / gRTH - gAspect) < 0.03f;
  if (crop) {
    LONG half = (LONG)(gRTH * 0.515f * SideBand()), cx = gRTW / 2;
    RECT r{ cx - half, 0, cx + half, (LONG)gRTH };
    if (gEngScissorOn && gEngRectSet) { if (gEngScissor.left > r.left) r.left = gEngScissor.left; if (gEngScissor.top > r.top) r.top = gEngScissor.top; if (gEngScissor.right < r.right) r.right = gEngScissor.right; if (gEngScissor.bottom < r.bottom) r.bottom = gEngScissor.bottom; if (r.right < r.left) r.right = r.left; if (r.bottom < r.top) r.bottom = r.top; }
    oSSR(d, &r); oSRS(d, D3DRS_SCISSORTESTENABLE, TRUE); gCropSets++;
  } else {
    if (gEngRectSet) oSSR(d, &gEngScissor);
    oSRS(d, D3DRS_SCISSORTESTENABLE, gEngScissorOn);
  }
}
static bool gStencilOn; static void FixDepthIfSet(IDirect3DDevice9* d);
static HRESULT WINAPI HkSRS(IDirect3DDevice9* d, D3DRENDERSTATETYPE st, DWORD v) {
  if (st == D3DRS_SCISSORTESTENABLE) { gEngScissorOn = v; ApplyCrop(d); return D3D_OK; }
  return oSRS(d, st, v);
}
static float gLodBias = 0.f; static float gGameBias[16];
typedef HRESULT(WINAPI* SSSFn)(IDirect3DDevice9*, DWORD, D3DSAMPLERSTATETYPE, DWORD); static SSSFn oSSS;
static HRESULT WINAPI HkSSS(IDirect3DDevice9* d, DWORD smp, D3DSAMPLERSTATETYPE t, DWORD v) {
  if (gLodBias != 0.f && smp < 16) {
    if (t == D3DSAMP_MIPMAPLODBIAS) { float f; memcpy(&f, &v, 4); gGameBias[smp] = f; f += gLodBias; memcpy(&v, &f, 4); }
    else if (t == D3DSAMP_MIPFILTER && v != D3DTEXF_NONE) { float f = gGameBias[smp] + gLodBias; DWORD b; memcpy(&b, &f, 4); oSSS(d, smp, D3DSAMP_MIPMAPLODBIAS, b); }
  }
  return oSSS(d, smp, t, v);
}
static HRESULT WINAPI HkSSR(IDirect3DDevice9* d, const RECT* r) {
  if (r) { gEngScissor = *r; gEngRectSet = true; }
  ApplyCrop(d);
  return D3D_OK;
}
static const bool kMsaa = true;
typedef HRESULT(WINAPI* SDSFn)(IDirect3DDevice9*, IDirect3DSurface9*); typedef HRESULT(WINAPI* GDSFn)(IDirect3DDevice9*, IDirect3DSurface9**);
static SDSFn oSDS; static GDSFn oGDS; static IDirect3DSurface9* gGameDS; static bool gGameDSSet;
struct OwnDS { UINT w, h; D3DMULTISAMPLE_TYPE ms; DWORD q; D3DFORMAT f; IDirect3DSurface9* s; }; static OwnDS gOwnDS[32]; static int gOwnDSN; static uint32_t gDSSwaps;
static void FreeOwnDS(IDirect3DDevice9* d) {
  if (gOwnDSN && oSDS && d) oSDS(d, nullptr);
  for (int i = 0; i < gOwnDSN; i++) if (gOwnDS[i].s) gOwnDS[i].s->Release(); gOwnDSN = 0;
  if (gGameDS) gGameDS->Release(); gGameDS = nullptr; gGameDSSet = false;
}
static void FixDepth(IDirect3DDevice9* d) {
  if (!oSDS || !gGameDSSet) return;
  IDirect3DSurface9* want = gGameDS; IDirect3DSurface9* rt = nullptr;
  if (gGameDS && SUCCEEDED(d->GetRenderTarget(0, &rt)) && rt) {
    D3DSURFACE_DESC r, z;
    bool sceneTarget = false;
    if (SUCCEEDED(rt->GetDesc(&r)) && SUCCEEDED(gGameDS->GetDesc(&z)) && r.Width == z.Width && r.Height == z.Height) { IDirect3DSurface9* bb = nullptr; if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) { sceneTarget = bb != rt; bb->Release(); } }
    { static uint64_t seen[48]; static int nSeen; uint64_t key = ((uint64_t)r.Width << 48) ^ ((uint64_t)r.Height << 34) ^ ((uint64_t)r.MultiSampleType << 30) ^ ((uint64_t)z.Width << 16) ^ ((uint64_t)z.Height << 2) ^ (sceneTarget ? 1 : 0); int q = 0; for (; q < nSeen; q++) if (seen[q] == key) break;
      if (q == nSeen && nSeen < 48) { seen[nSeen++] = key; Log("depth pair: target %ux%u (samples %d, usage %lu, fmt %d) with the game depth %ux%u (samples %d), scene target %d", r.Width, r.Height, (int)r.MultiSampleType, r.Usage, (int)r.Format, z.Width, z.Height, (int)z.MultiSampleType, (int)sceneTarget); } }
    if (!sceneTarget && SUCCEEDED(rt->GetDesc(&r)) && SUCCEEDED(gGameDS->GetDesc(&z)) && (r.MultiSampleType != z.MultiSampleType || r.Width > z.Width || r.Height > z.Height)) {
      int k = 0; for (; k < gOwnDSN; k++) { OwnDS& o = gOwnDS[k]; if (o.w == r.Width && o.h == r.Height && o.ms == r.MultiSampleType && o.q == r.MultiSampleQuality && o.f == z.Format) break; }
      if (k == gOwnDSN && gOwnDSN < 32) { OwnDS o{ r.Width, r.Height, r.MultiSampleType, r.MultiSampleQuality, z.Format, nullptr };
        HRESULT hc = d->CreateDepthStencilSurface(o.w, o.h, o.f, o.ms, o.q, FALSE, &o.s, nullptr);
        Log("depth buffer of the mod for a %ux%u target (samples %d) in place of the game's %ux%u (samples %d): 0x%08lx", r.Width, r.Height, (int)r.MultiSampleType, z.Width, z.Height, (int)z.MultiSampleType, hc);
        if (SUCCEEDED(hc)) { gOwnDS[gOwnDSN++] = o; oSDS(d, o.s); d->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.f, 0); } else k = 32; }
      if (k < gOwnDSN) { want = gOwnDS[k].s; gDSSwaps++; }
    }
    rt->Release();
  }
  oSDS(d, want);
}
static void FixDepthIfSet(IDirect3DDevice9* d) { if (gGameDSSet) FixDepth(d); }
static HRESULT WINAPI HkSDS(IDirect3DDevice9* d, IDirect3DSurface9* s) {
  if (s) s->AddRef(); if (gGameDS) gGameDS->Release(); gGameDS = s; gGameDSSet = true;
  FixDepth(d); return D3D_OK;
}
static HRESULT WINAPI HkGDS(IDirect3DDevice9* d, IDirect3DSurface9** out) {
  if (!gGameDSSet || !out) return oGDS(d, out);
  if (!gGameDS) { *out = nullptr; return D3DERR_NOTFOUND; }
  gGameDS->AddRef(); *out = gGameDS; return D3D_OK;
}
static HRESULT WINAPI HkSRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
  HRESULT hr = oSRT(d, i, s);
  if (i == 0 && SUCCEEDED(hr) && gGameDSSet) FixDepth(d);
  if (i == 0 && SUCCEEDED(hr)) { if (s) { D3DSURFACE_DESC ds; if (SUCCEEDED(s->GetDesc(&ds))) { gRTW = ds.Width; gRTH = ds.Height; } } else gRTW = gRTH = 0; ApplyCrop(d); }
  return hr;
}
static void PaceToHeadset() {
  if (!S || S->sessionState < 3 || S->sessionState > 5) return;
  static uint32_t last; double t = Now();
  const bool kEarlyPublish = GetCurrentThreadId() == gPresentTid;
  if (kEarlyPublish) while (gCapPending && PumpOldest(false)) {}
  while (S->xrFrames == last && Now() - t < 25.0) { if (kEarlyPublish && gCapPending) PumpOldest(false); Sleep(0); }
  last = S->xrFrames;
  gMsPace += Now() - t;
}
struct EyeCk { IDirect3DSurface9* rt; IDirect3DSurface9* sys; uint32_t serial, eye; bool used; };
static uint32_t gCkFixes, gMarkMatched, gMarkReused, gMarkDropped, gMarkMissed; static bool gSamePicture;
static EyeCk gEyeCk[3]; static int gEyeCkI; static uint32_t gCkOk, gCkWrongEye, gCkAhead, gCkBehind, gCkNoMark;
static void FreeEyeCheck() { for (auto& k : gEyeCk) { if (k.rt) k.rt->Release(); if (k.sys) k.sys->Release(); k = EyeCk{}; } }
static void EyeCheck(IDirect3DDevice9* dev, const FrameTag* tag) {
  if (!tag || !tag->stereo) return;
  static const bool kDelayedCheck = false;
  if (kDelayedCheck) {
  IDirect3DSurface9* bb = nullptr; if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
  D3DSURFACE_DESC d; bb->GetDesc(&d);
  float w = (float)d.Width, h = (float)d.Height, side = w < h ? w : h, band = side * SideBand(); LONG x = (LONG)((w - band) / 2.f + 2.f), y = (LONG)((h - side) / 2.f + side - 6.f);
  EyeCk& k = gEyeCk[gEyeCkI];
  if (!k.rt) { dev->CreateRenderTarget(4, 4, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &k.rt, nullptr); dev->CreateOffscreenPlainSurface(4, 4, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &k.sys, nullptr); }
  if (k.rt && k.sys) { RECT src{ x, y, x + 4, y + 4 }; if (SUCCEEDED(dev->StretchRect(bb, &src, k.rt, nullptr, D3DTEXF_POINT))) { k.serial = tag->serial; k.eye = tag->eye; k.used = true; } }
  bb->Release();
  EyeCk& o = gEyeCk[(gEyeCkI + 1) % 3];
  if (o.used && o.rt && o.sys && SUCCEEDED(dev->GetRenderTargetData(o.rt, o.sys))) { D3DLOCKED_RECT lr; if (SUCCEEDED(o.sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
      uint32_t px = *(uint32_t*)((uint8_t*)lr.pBits + lr.Pitch * 1 + 4 * 1); o.sys->UnlockRect();
      int r = (px >> 16) & 255, g = (px >> 8) & 255, b = px & 255;
      if (b < 170 || b > 230 || !(r < 40 || r > 215)) gCkNoMark++;
      else { uint32_t eye = r > 128 ? 1 : 0, s2 = (uint32_t)((g + 42) / 85) & 3; int ds = (int)((o.serial - s2) & 3);
        if (ds == 0 && eye == o.eye) gCkOk++; else if (ds == 0) gCkWrongEye++; else if (ds == 1) gCkAhead++; else if (ds == 3) gCkBehind++; else gCkWrongEye++;
        } }
    o.used = false; }
  gEyeCkI = (gEyeCkI + 1) % 3;
  }
  static DWORD tL; if (GetTickCount() - tL > 10000) { tL = GetTickCount(); if (gMarkMatched + gMarkMissed + gCkOk + gCkWrongEye + gCkAhead + gCkBehind + gCkNoMark) Log("eye check: %u right, %u with the other eye's label, %u labelled with a later frame, %u with an earlier frame, %u without a readable mark, %u frames without a camera got their own label | labels chosen by the mark: %u, of them the last one again %u, labels passed over %u, no fitting label %u", gCkOk, gCkWrongEye, gCkAhead, gCkBehind, gCkNoMark, gNoViewTags, gMarkMatched, gMarkReused, gMarkDropped, gMarkMissed); gCkOk = gCkWrongEye = gCkAhead = gCkBehind = gCkNoMark = gCkFixes = 0; gNoViewTags = 0; gMarkMatched = gMarkReused = gMarkDropped = gMarkMissed = 0; }
}
static IDirect3DSurface9 *gMkRt, *gMkSys;
static int ReadMarkNow(IDirect3DDevice9* dev) {
  IDirect3DSurface9* bb = nullptr; if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return -1;
  D3DSURFACE_DESC d; bb->GetDesc(&d);
  float w = (float)d.Width, h = (float)d.Height, side = w < h ? w : h, band = side * SideBand(); LONG x = (LONG)((w - band) / 2.f + 2.f), y = (LONG)((h - side) / 2.f + side - 6.f);
  if (!gMkRt) { dev->CreateRenderTarget(4, 4, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &gMkRt, nullptr); dev->CreateOffscreenPlainSurface(4, 4, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &gMkSys, nullptr); }
  int res = -1; RECT src{ x, y, x + 4, y + 4 };
  if (gMkRt && gMkSys && SUCCEEDED(dev->StretchRect(bb, &src, gMkRt, nullptr, D3DTEXF_POINT)) && SUCCEEDED(dev->GetRenderTargetData(gMkRt, gMkSys))) {
    D3DLOCKED_RECT lr; if (SUCCEEDED(gMkSys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) { uint32_t px = *(uint32_t*)((uint8_t*)lr.pBits + lr.Pitch * 1 + 4 * 1); gMkSys->UnlockRect();
      int r = (px >> 16) & 255, g = (px >> 8) & 255, b = px & 255;
      if (b >= 170 && b <= 230 && (r < 40 || r > 215)) res = ((r > 128 ? 1 : 0) << 2) | (((g + 42) / 85) & 3); } }
  bb->Release(); return res;
}
static void FreeMarkRead() { if (gMkRt) gMkRt->Release(); if (gMkSys) gMkSys->Release(); gMkRt = gMkSys = nullptr; }
static void OnPresent(IDirect3DDevice9* dev) {
  ApplyCrop(dev);
  gPresentTid = GetCurrentThreadId();
  if (!gPairActive) PaceToHeadset();
  else if (gPresentTid != gGameTid) while (gCapPending && PumpOldest(false)) {}
  { static DWORD tP; static uint32_t lastPairs; if (gTwoEyesHook && GetTickCount() - tP >= 10000) { tP = GetTickCount(); Log("both eyes per step: %u pairs in 10 s, rendering thread %s", gPairs - lastPairs, GetCurrentThreadId() == gGameTid ? "off (-onethread)" : "on"); lastPairs = gPairs; } }
  gFrames++; gFpsN++;
  DWORD now = GetTickCount();
  { double tn = Now(); if (gLastFrame > 0) { gMsFrame += tn - gLastFrame; gMsN++; } gLastFrame = tn; }
  { static double prev, maxMs; static uint32_t n16, n25, n40, nAll; static DWORD tL; static int told; double tn = Now();
    if (prev > 0 && S && S->mode == MODE_STEREO) { double d = tn - prev; nAll++; if (d > maxMs) maxMs = d; if (d > 16.0) n16++; if (d > 25.0) n25++; if (d > 40.0) n40++;
      if (d > 25.0 && told < 6) { told++; Log("timing: a game frame took %.1f ms", d); } }
    prev = tn;
    if (now - tL >= 10000) { tL = now; told = 0; if (nAll) Log("timing: %u game frames in 3D, longer than 16 ms %u, than 25 ms %u, than 40 ms %u, longest %.1f ms", nAll, n16, n25, n40, maxMs); nAll = n16 = n25 = n40 = 0; maxMs = 0; } }
  if (now - gFpsT >= 10000) { if (gMsN) { Log("timing ms per frame: total %.1f | stretch %.1f readback %.1f render-thread copy %.1f present %.1f pace %.1f | worker copy %.1f | queue full %u times | side crop %d, applied %u | hand-off: card %u memory %u | depth swaps %u", gMsFrame / gMsN, gMsStretch / gMsN, gMsRead / gMsN, gMsCopy / gMsN, gMsPresent / gMsN, gMsPace / gMsN, gMsWorker / gMsN, gBlocked, (int)gCropEnabled, gCropSets, gGpuFrames, gMemFrames, gDSSwaps); Log("mod ms per frame: script calls %.2f (%u calls), events %.2f, of these view %.2f, after drawing %.2f, laser %.2f | displays %.2f, body %.2f, weapon %.2f, snow %.2f, menu arrow %.2f, lamp search %.2f", gModPI / gMsN, gModPICalls / gMsN, gModPE / gMsN, gModView / gMsN, gModPost / gMsN, gModLaser / gMsN, gModHud / gMsN, gModBody / gMsN, gModWeapon / gMsN, gModSnow / gMsN, gModCursor / gMsN, gModLamp / gMsN); gModLamp = 0; gModPI = gModPE = gModView = gModPost = gModLaser = gModHud = gModBody = gModWeapon = gModSnow = gModCursor = 0; gModPICalls = 0; gCropSets = 0; gDSSwaps = 0; gGpuFrames = gMemFrames = 0; gBlocked = 0; gMsWorker = 0; gMsPace = 0; gMsFrame = gMsStretch = gMsRead = gMsCopy = gMsPresent = 0; gMsN = 0; } gVpMaxW = gVpMaxH = 0; Log("game HUD hide calls %u, game ticks %u", gHudHides, gTickSeen); gHudHides = 0; gTickSeen = 0; Log("fps %.1f frames %u | mode %u view %u fov %u aim %u post %u hand %u underflow %u pe %u pawn %p fov %.1f", gFpsN * 1000.f / (now - gFpsT), gFrames, S ? S->mode : 99, gViewCalls, gFovCalls, gAimCalls, gPostCalls, gHandSet, gUnderflow, gPeCalls, gLastPawn, gFovDeg); gFpsT = now; gFpsN = 0; }
  FrameTag tag{};
  static FrameTag lastTag; static bool haveLast; bool have = false;
  static uint32_t nMk; bool readMk = S && S->mode == MODE_STEREO && (!gPairActive || (++nMk % 8) == 0);
  int mk = readMk ? ReadMarkNow(dev) : -1;
  if (mk >= 0) {
    if (haveLast && lastTag.stereo && !lastTag.noview && (lastTag.serial & 3) == (uint32_t)(mk & 3) && lastTag.eye == (uint32_t)(mk >> 2)) { tag = lastTag; have = true; gMarkReused++; gSamePicture = true; }
    else for (int tries = 0; tries < 6; tries++) { FrameTag t{}; if (!PopTag(t)) break; if (t.stereo && !t.noview && (t.serial & 3) == (uint32_t)(mk & 3) && t.eye == (uint32_t)(mk >> 2)) { tag = t; have = true; break; } gMarkDropped++; }
    if (have) gMarkMatched++; else gMarkMissed++;
  } else have = PopTag(tag);
  if (have) { lastTag = tag; haveLast = true; }
  if (gPairs >= 300 && gPairs <= 311 && S && S->syncEyes) Log("pair check, picture shown (thread %lu): mark eye %d bits %d, label eye %u serial %u step %u%s", GetCurrentThreadId(), mk >> 2, mk & 3, have ? tag.eye : 9u, have ? tag.serial : 0u, have ? tag.step : 0u, gSamePicture ? ", same picture as the last" : "");
  EyeCheck(dev, have ? &tag : nullptr);
  { static int plain; if (have && tag.stereo) plain = 0; else if (++plain >= (gPairActive ? 24 : 3) && S && S->mode == MODE_STEREO) { Log("no camera for %d pictures: floating screen (load)", plain); S->mode = MODE_SCREEN; gWantMode = MODE_SCREEN; } }
  VrPose p{}; p.qw = 1; VrFov f{ -1, 1, 1, -1 };
  if (gSamePicture) { gSamePicture = false; }
  else if (have && tag.stereo) { gCapStep = tag.step; CaptureFrame(dev, tag.eye, false, tag.pose, tag.src, tag.yaw); }
  else if (S && S->mode == MODE_STEREO) { static uint32_t skipped; if (skipped++ < 5) Log("frame without a view in 3D: the eyes keep their last image"); }
  else { static int noView; noView = have ? 0 : noView + 1; CaptureFrame(dev, 0, true, p, f, 0, noView >= 4); }
}
static void PointerTick();
static IDirect3DTexture9* gBtnTex; static int gBtnTexDeg = -1, gBtnTexHover = -1; static volatile bool gBtnShown;
static const UINT kBtnTW = 576, kBtnTH = 64; static float kBtnU0 = 0.2724f, kBtnV0 = 0.4486f, kBtnU1 = 0.7229f, kBtnV1 = 0.4987f;
static bool BtnHit(float u, float v) { return gBtnShown && u >= kBtnU0 && u <= kBtnU1 && v >= kBtnV0 && v <= kBtnV1; }
static void MakeBtnTex(IDirect3DDevice9* d, int deg, bool hover) {
  if (!gBtnTex && FAILED(d->CreateTexture(kBtnTW, kBtnTH, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &gBtnTex, nullptr))) { gBtnTex = nullptr; return; }
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = kBtnTW; bi.bmiHeader.biHeight = -(LONG)kBtnTH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); if (!bm) { DeleteDC(dc); return; }
  HGDIOBJ oldB = SelectObject(dc, bm); memset(bits, 0, kBtnTW * kBtnTH * 4);
  HFONT fnt = CreateFontW(-34, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift");
  HGDIOBJ oldF = SelectObject(dc, fnt); SetBkMode(dc, TRANSPARENT);
  RECT rl{ 22, 0, (LONG)kBtnTW - 22, (LONG)kBtnTH };
  SetTextColor(dc, RGB(255, 0, 0)); DrawTextW(dc, L"DREHEN IN SCHRITTEN", -1, &rl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  wchar_t val[16]; if (deg) _snwprintf(val, 16, L"%d\u00B0", deg); else wcscpy(val, L"AUS");
  SetTextColor(dc, RGB(0, 255, 0)); DrawTextW(dc, val, -1, &rl, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  GdiFlush();
  D3DLOCKED_RECT lr; if (SUCCEEDED(gBtnTex->LockRect(0, &lr, nullptr, D3DLOCK_DISCARD))) {
    const uint8_t* s = (const uint8_t*)bits;
    for (UINT y = 0; y < kBtnTH; y++) { uint32_t* row = (uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch);
      for (UINT x = 0; x < kBtnTW; x++) { const uint8_t* p = s + (y * kBtnTW + x) * 4; float cl = p[2] / 255.f, cv = p[1] / 255.f;
        bool border = x < 3 || y < 3 || x >= kBtnTW - 3 || y >= kBtnTH - 3;
        float r = 14, g = 18, b = 22, a = hover ? 225 : 200;
        if (border) { r = hover ? 240 : 150; g = hover ? 170 : 155; b = hover ? 60 : 160; a = 255; }
        r += (235 - r) * cl; g += (238 - g) * cl; b += (240 - b) * cl;
        float vr = deg ? 245 : 150, vg = deg ? 170 : 150, vb = deg ? 50 : 150; r += (vr - r) * cv; g += (vg - g) * cv; b += (vb - b) * cv;
        row[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b; } }
    gBtnTex->UnlockRect(0); gBtnTexDeg = deg; gBtnTexHover = hover; }
  SelectObject(dc, oldF); DeleteObject(fnt); SelectObject(dc, oldB); DeleteObject(bm); DeleteDC(dc);
}
static void DrawSnapButton(IDirect3DDevice9* d) {
  if (gHavePawn) { kBtnU0 = 0.2794f; kBtnV0 = 0.4508f; kBtnU1 = 0.7240f; kBtnV1 = 0.4978f; } else { kBtnU0 = 0.1476f; kBtnV0 = 0.4776f; kBtnU1 = 0.5070f; kBtnV1 = 0.5232f; }
  bool show = gOptView == 1 && S && S->mode == MODE_SCREEN && S->hostPid; gBtnShown = show; return;
  bool hover = S->ptrHit && BtnHit(S->ptrU, S->ptrV); int deg = gSnapDeg;
  if (!gBtnTex || deg != gBtnTexDeg || (int)hover != gBtnTexHover) MakeBtnTex(d, deg, hover);
  if (!gBtnTex) return;
  IDirect3DSurface9* bb = nullptr; if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
  D3DSURFACE_DESC bd; bb->GetDesc(&bd);
  IDirect3DStateBlock9* sb = nullptr; if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &sb)) || !sb) { bb->Release(); return; }
  IDirect3DSurface9* oldRT = nullptr; d->GetRenderTarget(0, &oldRT);
  d->SetRenderTarget(0, bb); D3DVIEWPORT9 vp{ 0, 0, bd.Width, bd.Height, 0.f, 1.f }; d->SetViewport(&vp);
  if (SUCCEEDED(d->BeginScene())) {
    d->SetVertexShader(nullptr); d->SetPixelShader(nullptr); d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    d->SetRenderState(D3DRS_ZENABLE, FALSE); d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE); d->SetRenderState(D3DRS_STENCILENABLE, FALSE); d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE); d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE); d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD); d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE); d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf); d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE); d->SetRenderState(D3DRS_LIGHTING, FALSE); d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID); oSRS(d, D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetTexture(0, gBtnTex); d->SetTexture(1, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0); d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE); d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE); d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    float x0 = kBtnU0 * bd.Width - 0.5f, x1 = kBtnU1 * bd.Width - 0.5f, y0 = kBtnV0 * bd.Height - 0.5f, y1 = kBtnV1 * bd.Height - 0.5f;
    struct V { float x, y, z, w, u, v; } q[4] = { { x0, y0, 0, 1, 0, 0 }, { x1, y0, 0, 1, 1, 0 }, { x0, y1, 0, 1, 0, 1 }, { x1, y1, 0, 1, 1, 1 } };
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    d->EndScene();
  }
  if (oldRT) { d->SetRenderTarget(0, oldRT); oldRT->Release(); }
  sb->Apply(); sb->Release(); bb->Release();
  static int lg; if (lg++ < 3) Log("snap turn button drawn on options page %d", (int)gOptView);
}
#include "savemenu.inl"
static HRESULT WINAPI HkPresent(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND c, const RGNDATA* e) { PointerTick(); DrawSnapButton(d); SaveMenuFrame(d); OnPresent(d); double t = Now(); HRESULT r = oPresent(d, a, b, c, e); gMsPresent += Now() - t; return r; }
static HRESULT WINAPI HkSCPresent(IDirect3DSwapChain9* s, const RECT* a, const RECT* b, HWND c, const RGNDATA* e, DWORD fl) {
  IDirect3DDevice9* d = nullptr; PointerTick(); if (SUCCEEDED(s->GetDevice(&d)) && d) { OnPresent(d); d->Release(); }
  double t = Now(); HRESULT r = oSCPresent(s, a, b, c, e, fl); gMsPresent += Now() - t; return r;
}
static HRESULT WINAPI HkReset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) { FreeSaveMenu(); if (gBtnTex) { gBtnTex->Release(); gBtnTex = nullptr; gBtnTexDeg = -1; } gRTW = gRTH = 0; gEngScissorOn = 0; gEngRectSet = false; FreeAllCaptures(); FreeEyeCheck(); FreeMarkRead(); FreeOwnDS(d); HRESULT r = oReset(d, p); Log("Reset %ux%u -> 0x%08lx", p->BackBufferWidth, p->BackBufferHeight, r); return r; }
static void** VT(void* o) { return *(void***)o; }
void* gOSetViewport;
HRESULT WINAPI HkSetViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* v) {
  if (v) { if ((LONG)v->Width > gVpMaxW) gVpMaxW = v->Width; if ((LONG)v->Height > gVpMaxH) gVpMaxH = v->Height; }
  return ((HRESULT(WINAPI*)(IDirect3DDevice9*, const D3DVIEWPORT9*))gOSetViewport)(d, v);
}
static bool gIsEx; static uint32_t gManagedMoved;
typedef HRESULT(WINAPI* CTexFn)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*);
typedef HRESULT(WINAPI* CVolFn)(IDirect3DDevice9*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DVolumeTexture9**, HANDLE*);
typedef HRESULT(WINAPI* CCubeFn)(IDirect3DDevice9*, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DCubeTexture9**, HANDLE*);
typedef HRESULT(WINAPI* CVbFn)(IDirect3DDevice9*, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**, HANDLE*);
typedef HRESULT(WINAPI* CIbFn)(IDirect3DDevice9*, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9**, HANDLE*);
static CTexFn oCTex; static CVolFn oCVol; static CCubeFn oCCube; static CVbFn oCVb; static CIbFn oCIb;
static void Unmanage(D3DPOOL& p, DWORD& u) { if (p != D3DPOOL_MANAGED) return; p = D3DPOOL_DEFAULT; u |= D3DUSAGE_DYNAMIC; if (gManagedMoved++ == 0) Log("9Ex: managed resources go to graphics card memory as dynamic ones"); }
static HRESULT WINAPI HkCTex(IDirect3DDevice9* d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** o, HANDLE* s) { Unmanage(p, u); HRESULT r = oCTex(d, w, h, l, u, f, p, o, s); if (FAILED(r)) { static int n; if (n++ < 5) Log("9Ex texture %ux%u fmt %d usage 0x%lx failed 0x%08lx", w, h, (int)f, u, r); } return r; }
static HRESULT WINAPI HkCVol(IDirect3DDevice9* d, UINT w, UINT h, UINT z, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DVolumeTexture9** o, HANDLE* s) { Unmanage(p, u); return oCVol(d, w, h, z, l, u, f, p, o, s); }
static HRESULT WINAPI HkCCube(IDirect3DDevice9* d, UINT e, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DCubeTexture9** o, HANDLE* s) { Unmanage(p, u); return oCCube(d, e, l, u, f, p, o, s); }
static HRESULT WINAPI HkCVb(IDirect3DDevice9* d, UINT n, DWORD u, DWORD fvf, D3DPOOL p, IDirect3DVertexBuffer9** o, HANDLE* s) { Unmanage(p, u); return oCVb(d, n, u, fvf, p, o, s); }
static HRESULT WINAPI HkCIb(IDirect3DDevice9* d, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DIndexBuffer9** o, HANDLE* s) { Unmanage(p, u); return oCIb(d, n, u, f, p, o, s); }
static HRESULT WINAPI HkCreateDevice(IDirect3D9* self, UINT ad, D3DDEVTYPE t, HWND w, DWORD fl, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
  Log("CreateDevice adapter %u %ux%u windowed=%d fmt=%d ms=%d hwnd=%p ex=%d", ad, pp->BackBufferWidth, pp->BackBufferHeight, pp->Windowed, (int)pp->BackBufferFormat, (int)pp->MultiSampleType, w, (int)gIsEx);
  HRESULT r = oCreateDevice(self, ad, t, w, fl, pp, out);
  if (FAILED(r) && gIsEx) {
    gIsEx = false; Log("9Ex device failed 0x%08lx: plain DirectX 9", r);
    auto f = RealFn<IDirect3D9*(WINAPI*)(UINT)>("Direct3DCreate9"); IDirect3D9* p = f ? f(D3D_SDK_VERSION) : nullptr; if (p) r = p->CreateDevice(ad, t, w, fl, pp, out);
  }
  if (SUCCEEDED(r) && !gDev && gIsEx) {
    MH_CreateHook(VT(*out)[23], (void*)HkCTex, (void**)&oCTex); MH_EnableHook(VT(*out)[23]);
    MH_CreateHook(VT(*out)[24], (void*)HkCVol, (void**)&oCVol); MH_EnableHook(VT(*out)[24]);
    MH_CreateHook(VT(*out)[25], (void*)HkCCube, (void**)&oCCube); MH_EnableHook(VT(*out)[25]);
    MH_CreateHook(VT(*out)[26], (void*)HkCVb, (void**)&oCVb); MH_EnableHook(VT(*out)[26]);
    MH_CreateHook(VT(*out)[27], (void*)HkCIb, (void**)&oCIb); MH_EnableHook(VT(*out)[27]);
    Log("9Ex device ready");
  }
  if (SUCCEEDED(r) && !gDev) {
    gDev = *out; gHwnd = w ? w : pp->hDeviceWindow;
    if (gBigSide && pp->Windowed) { BigWindow(gHwnd); gBigWnd = gHwnd; }
    { typedef HRESULT(WINAPI* SVP)(IDirect3DDevice9*, const D3DVIEWPORT9*); extern HRESULT WINAPI HkSetViewport(IDirect3DDevice9*, const D3DVIEWPORT9*); extern void* gOSetViewport; MH_CreateHook(VT(gDev)[47], (void*)HkSetViewport, &gOSetViewport); MH_EnableHook(VT(gDev)[47]); (void)sizeof(SVP); }
    MH_CreateHook(VT(gDev)[17], (void*)HkPresent, (void**)&oPresent); MH_EnableHook(VT(gDev)[17]);
    MH_CreateHook(VT(gDev)[16], (void*)HkReset, (void**)&oReset); MH_EnableHook(VT(gDev)[16]);
    MH_CreateHook(VT(gDev)[57], (void*)HkSRS, (void**)&oSRS); MH_EnableHook(VT(gDev)[57]);
    MH_CreateHook(VT(gDev)[75], (void*)HkSSR, (void**)&oSSR); MH_EnableHook(VT(gDev)[75]);
    if (gLodBias != 0.f) { MH_CreateHook(VT(gDev)[69], (void*)HkSSS, (void**)&oSSS); MH_EnableHook(VT(gDev)[69]); }
    MH_CreateHook(VT(gDev)[37], (void*)HkSRT, (void**)&oSRT); MH_EnableHook(VT(gDev)[37]);
    if (kMsaa) { MH_CreateHook(VT(gDev)[39], (void*)HkSDS, (void**)&oSDS); MH_EnableHook(VT(gDev)[39]); MH_CreateHook(VT(gDev)[40], (void*)HkGDS, (void**)&oGDS); MH_EnableHook(VT(gDev)[40]); }
    IDirect3DSwapChain9* sc = nullptr;
    if (SUCCEEDED(gDev->GetSwapChain(0, &sc)) && sc) { void* fn = VT(sc)[3]; if (MH_CreateHook(fn, (void*)HkSCPresent, (void**)&oSCPresent) == MH_OK) MH_EnableHook(fn); sc->Release(); }
    Log("device hooks installed");
  }
  return r;
}
static void HookD3D(IDirect3D9* d) {
  static bool done; if (done || !d) return; done = true;
  MH_CreateHook(VT(d)[16], (void*)HkCreateDevice, (void**)&oCreateDevice); MH_EnableHook(VT(d)[16]);
  Log("IDirect3D9 hooked");
}
extern "C" {
IDirect3D9* WINAPI Direct3DCreate9(UINT v) {
  auto f = RealFn<IDirect3D9*(WINAPI*)(UINT)>("Direct3DCreate9");
  if (!Exists(L"lp3vr-9ex.off")) {
    auto fx = RealFn<HRESULT(WINAPI*)(UINT, IDirect3D9Ex**)>("Direct3DCreate9Ex"); IDirect3D9Ex* x = nullptr;
    if (fx && SUCCEEDED(fx(v, &x)) && x) { gIsEx = true; Log("Direct3DCreate9(%u) -> 9Ex %p", v, x); HookD3D((IDirect3D9*)x); return (IDirect3D9*)x; }
    Log("9Ex not available: plain DirectX 9");
  }
  IDirect3D9* d = f ? f(v) : nullptr; Log("Direct3DCreate9(%u) -> %p", v, d); HookD3D(d); return d;
}
HRESULT WINAPI Direct3DCreate9Ex(UINT v, IDirect3D9Ex** o) {
  auto f = RealFn<HRESULT(WINAPI*)(UINT, IDirect3D9Ex**)>("Direct3DCreate9Ex");
  HRESULT r = f ? f(v, o) : E_FAIL; Log("Direct3DCreate9Ex(%u) -> 0x%08lx", v, r); if (SUCCEEDED(r)) HookD3D((IDirect3D9*)*o); return r;
}
}

typedef DWORD(WINAPI* XGetFn)(DWORD, XINPUT_STATE*);
typedef DWORD(WINAPI* XSetFn)(DWORD, XINPUT_VIBRATION*);
static XGetFn oXGet; static XSetFn oXSet;
static DWORD gXPacket;
static bool gL3Chord, gL3Was; static DWORD gL3Pulse;
static SHORT Ax(float v) { if (v > 1) v = 1; if (v < -1) v = -1; return (SHORT)(v * 32767); }
static bool gPointerActive, gPtrL, gPtrR; static DWORD gBothSince, gScrollT;
static volatile bool gVirtOn; static volatile LONG gVirtX, gVirtY; static int gPtrCX, gPtrCY = -1;
static void RealMouse(DWORD flag, DWORD data = 0) { INPUT i{}; i.type = INPUT_MOUSE; i.mi.dwFlags = flag; i.mi.mouseData = data; SendInput(1, &i, sizeof i); }
static bool ParkCursor(const RECT& rc, const POINT& o) {
  MONITORINFO mi{ sizeof mi }; if (!GetMonitorInfoW(MonitorFromWindow(gHwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  LONG l = o.x > mi.rcWork.left ? o.x : mi.rcWork.left, r = o.x + rc.right < mi.rcWork.right ? o.x + rc.right : mi.rcWork.right, t = o.y > mi.rcWork.top ? o.y : mi.rcWork.top, bm = o.y + rc.bottom < mi.rcWork.bottom ? o.y + rc.bottom : mi.rcWork.bottom;
  if (r - l < 16 || bm - t < 16) return false;
  POINT c{ (l + r) / 2, (t + bm) / 2 }; if (WindowFromPoint(c) != gHwnd) return false;
  SetCursorPos(c.x, c.y); return true;
}
static void BringGameForward() {
  INPUT k[2]{}; k[0].type = k[1].type = INPUT_KEYBOARD; k[0].ki.wVk = k[1].ki.wVk = VK_MENU; k[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, k, sizeof(INPUT)); BOOL ok = SetForegroundWindow(gHwnd); Log("pointer: bringing the game to the front: %d", ok);
}
static void PointerStep() {
  uint32_t b = S->buttons; DWORD now = GetTickCount();
  bool both = (b & BTN_LSTICK) && (b & BTN_RSTICK);
  if (both) { if (!gBothSince) gBothSince = now; else if (now - gBothSince > 3000 && gBothSince != 1) { gForceScreen = !gForceScreen; gBothSince = 1; Log("manual screen toggle: %d", gForceScreen); } }
  else gBothSince = 0;
  bool testP = now < gTestPtrUntil; float pU = testP ? gTestPtrU : S->ptrU, pV = testP ? gTestPtrV : S->ptrV; bool trigL = testP ? now < gTestClickUntil : S->trigger[1] > 0.6f;
  bool wantPointer = S->mode == MODE_SCREEN && (testP || (S->ptrHit && !gNoPointer)) && gHwnd;
  if (gNoPointer && !testP) gVirtOn = false;
  HWND fgw = GetForegroundWindow(); gPointerActive = wantPointer;
  { static DWORD awaySince, lastFwd, padAt; if (b || fabsf(S->stick[0][0]) > 0.3f || fabsf(S->stick[0][1]) > 0.3f || fabsf(S->stick[1][0]) > 0.3f || fabsf(S->stick[1][1]) > 0.3f || S->trigger[0] > 0.3f || S->trigger[1] > 0.3f) padAt = now;
    { static float lu, lv; if (S->ptrHit && (fabsf(S->ptrU - lu) > 0.01f || fabsf(S->ptrV - lv) > 0.01f)) { padAt = now; lu = S->ptrU; lv = S->ptrV; } }
    if (fgw != gHwnd && gHwnd && IsWindowVisible(gHwnd)) { if (!awaySince) awaySince = now; else if (now - awaySince > 1000 && now - padAt < 1000 && now - lastFwd > 3000) { lastFwd = now; Log("pointer: the game is behind another window while the controllers are used"); BringGameForward(); } } else awaySince = 0; }
  { static HWND lastFg; if (fgw != lastFg) { Log("pointer: game in front %d", fgw == gHwnd); lastFg = fgw; } }
  if (S->mode != MODE_SCREEN) gVirtOn = false;
  if (!gPointerActive) {
    if (gPtrL) { RealMouse(MOUSEEVENTF_LEFTUP); gPtrL = false; }
    if (gPtrR) { RealMouse(MOUSEEVENTF_RIGHTUP); gPtrR = false; }
    return;
  }
  RECT rc; POINT o{ 0, 0 };
  if (!(oGCR ? oGCR(gHwnd, &rc) : GetClientRect(gHwnd, &rc)) || !ClientToScreen(gHwnd, &o)) return;
  int cx = (int)(pU * rc.right), cy = (int)(pV * rc.bottom);
  gVirtX = o.x + cx; gVirtY = o.y + cy; gVirtOn = true;
  bool l = trigL, r = S->squeeze[1] > 0.6f;
  bool moved = cx != gPtrCX || cy != gPtrCY;
  static bool trigWas; static int clkStage; static DWORD clkT0; bool edge = l && !trigWas; trigWas = l;
  if (edge && SaveMenuClick(pU, pV)) edge = false;
  if (edge && BtnHit(pU, pV)) { gSnapDeg = gSnapDeg == 30 ? 45 : gSnapDeg == 45 ? 0 : 30; SnapSave(); Log("snap turn button: %d degrees (0 = smooth)", (int)gSnapDeg); edge = false; }
  if (edge && RateHit(pU, pV)) { gRefreshHz = NextRefresh(); RefreshSave(); if (S) S->refreshWant = (uint32_t)gRefreshHz; Log("refresh rate item: %d Hz (0 = headset software)", (int)gRefreshHz); edge = false; }
  if (moved) { gPtrCX = cx; gPtrCY = cy; PostMessageW(gHwnd, WM_MOUSEMOVE, gPtrR ? MK_RBUTTON : 0, MAKELPARAM(cx, cy)); }
  { static DWORD tNudge; static int sign = 1; if (fgw == gHwnd && ((moved && !gScenePointer) || edge || clkStage) && now - tNudge >= 16) { tNudge = now; INPUT n{}; n.type = INPUT_MOUSE; n.mi.dwFlags = MOUSEEVENTF_MOVE; n.mi.dx = 3 * sign; sign = -sign; SendInput(1, &n, sizeof n); } }
  if ((edge || (r && !gPtrR)) && fgw != gHwnd) BringGameForward();
  if (edge) {
    if (ParkCursor(rc, o)) { clkStage = 1; clkT0 = now; Log("pointer click at %.2f %.2f", pU, pV); }
    else { static DWORD tBlock; if (now - tBlock > 5000) { tBlock = now; Log("pointer: click held back, another window covers the game or the game is off screen"); } }
  }
  if (clkStage == 1 && now - clkT0 >= 50) { RealMouse(MOUSEEVENTF_LEFTDOWN); gPtrL = true; clkStage = 2; }
  if (clkStage == 2 && now - clkT0 >= 100) { RealMouse(MOUSEEVENTF_LEFTUP); gPtrL = false; clkStage = 0; }
  if (r != gPtrR) { if (!r || ParkCursor(rc, o)) { RealMouse(r ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP); gPtrR = r; } }
  float sy = S->stick[1][1];
  if (fabsf(sy) > 0.5f && now - gScrollT > 150) { if (fgw == gHwnd) RealMouse(MOUSEEVENTF_WHEEL, (DWORD)(sy > 0 ? WHEEL_DELTA : -WHEEL_DELTA)); gScrollT = now; }
}
static LRESULT CALLBACK BigWndProc(HWND h, UINT m, WPARAM w, LPARAM l); static int gSmallX, gSmallY, gSmallW, gSmallH; static bool gSmallMoved; static HWND gSmallWnd;
static void KeepWindowSmall() {
  static DWORD next; DWORD now = GetTickCount(); if (!gSmallWnd || !gSmallW || (int32_t)(now - next) < 0) return;
  next = now + 500;
  RECT r; if (!GetWindowRect(gSmallWnd, &r)) return;
  if (r.right - r.left == gSmallW && r.bottom - r.top == gSmallH) return;
  if (GetCapture() == gSmallWnd) return;
  static int n; WNDPROC cur = (WNDPROC)GetWindowLongPtrW(gSmallWnd, GWLP_WNDPROC);
  if (n++ < 6) Log("window: found %ldx%ld, window procedure ours %d, style 0x%lx, setting %dx%d", r.right - r.left, r.bottom - r.top, cur == BigWndProc, (long)GetWindowLongW(gSmallWnd, GWL_STYLE), gSmallW, gSmallH);
  SetWindowPos(gSmallWnd, nullptr, gSmallMoved ? r.left : gSmallX, gSmallMoved ? r.top : gSmallY, gSmallW, gSmallH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}
static void PointerTick() {
  KeepWindowSmall();
  if (!S || S->sessionState < 3 || S->sessionState > 5 || !S->hostPid) { gVirtOn = false; return; }
  PointerStep();
}
static DWORD WINAPI HkXGet(DWORD user, XINPUT_STATE* st) {
  bool synth = gSynthOn && GetTickCount() < gSynthUntil;
  if (gSynthOn && !synth) { gSynthOn = false; gSynthBtn = 0; gSynthLX = gSynthLY = gSynthRX = gSynthRY = gSynthRT = gSynthLT = 0; }
  if (user == 0 && synth) {
    ZeroMemory(st, sizeof *st); st->dwPacketNumber = ++gXPacket; st->Gamepad.wButtons = (WORD)gSynthBtn;
    st->Gamepad.sThumbLX = Ax(gSynthLX); st->Gamepad.sThumbLY = Ax(gSynthLY); st->Gamepad.sThumbRX = Ax(gSynthRX); st->Gamepad.sThumbRY = Ax(gSynthRY);
    st->Gamepad.bRightTrigger = (BYTE)(gSynthRT * 255); st->Gamepad.bLeftTrigger = (BYTE)(gSynthLT * 255);
    return ERROR_SUCCESS;
  }
  if (user != 0 || !S || S->sessionState < 3 || S->sessionState > 5 || !S->hostPid) return oXGet ? oXGet(user, st) : ERROR_DEVICE_NOT_CONNECTED;
  ZeroMemory(st, sizeof *st);
  st->dwPacketNumber = ++gXPacket;
  XINPUT_GAMEPAD& g = st->Gamepad;
  uint32_t b = S->buttons;
  bool l3 = b & BTN_LSTICK, r3 = b & BTN_RSTICK, both = l3 && r3;
  float rx = S->stick[1][0], ry = S->stick[1][1];
  g.sThumbLX = Ax(S->stick[0][0]); g.sThumbLY = Ax(S->stick[0][1]);
  if (gTwistMove) {
    static float userAng, outAng, dirSm; static bool had; static double tLast; double tn = Now(); float dt = had ? (float)((tn - tLast) / 1000.0) : 0.f; tLast = tn; if (dt > 0.1f) dt = 0.1f;
    float lx = S->stick[0][0], ly = S->stick[0][1], mag = sqrtf(lx * lx + ly * ly);
    if (mag > 0.45f) {
      float a = atan2f(ly, lx);
      if (!had) { userAng = a; outAng = a; had = true; }
      float d = a - userAng; while (d > 3.14159f) d -= 6.28318f; while (d < -3.14159f) d += 6.28318f; userAng = a;
      if (dt > 0.f) dirSm += ((d / dt) - dirSm) * 0.2f;
      float speed = fabsf(dirSm) > 0.5f ? (dirSm > 0 ? 1.f : -1.f) * 9.f : 0.f;
      outAng = speed != 0.f ? outAng + speed * dt : a;
      g.sThumbLX = Ax(cosf(outAng)); g.sThumbLY = Ax(sinf(outAng));
    } else { had = false; dirSm = 0.f; }
  }
  bool menuMode = S->mode == MODE_SCREEN;
  WORD w = 0;
  if (l3 && gWinchedMove) { w |= XINPUT_GAMEPAD_LEFT_THUMB; gL3Chord = true; }
  if (l3 && !both) {
    if (ry > 0.6f) { w |= XINPUT_GAMEPAD_DPAD_UP; gL3Chord = true; }
    if (ry < -0.6f) { w |= XINPUT_GAMEPAD_DPAD_DOWN; gL3Chord = true; }
    if (rx < -0.6f) { w |= XINPUT_GAMEPAD_DPAD_LEFT; gL3Chord = true; }
    if (rx > 0.6f) { w |= XINPUT_GAMEPAD_DPAD_RIGHT; gL3Chord = true; }
    if (b & BTN_MENU) { w |= XINPUT_GAMEPAD_BACK; gL3Chord = true; }
    if (b & (BTN_X | BTN_Y | BTN_B | BTN_A)) gL3Chord = true;
    static uint32_t prevChord; uint32_t now2 = b & (BTN_X | BTN_Y);
    if ((now2 & BTN_X) && !(prevChord & BTN_X)) gPendAction = L"ChangeAmmo";
    if ((now2 & BTN_Y) && !(prevChord & BTN_Y)) gPendAction = L"SwitchToPistol";
    prevChord = now2;
  } else {
    { float rxOut = menuMode ? rx : rx * gTurnScale;
      if (!menuMode && gSnapActive) rxOut = 0.f;
      if (!menuMode && (int32_t)(gSnapPulseUntil - GetTickCount()) > 0) rxOut = gSnapPulseDir;
      float ryOut = ry;
      if ((!menuMode || gHeadFollowMove) && gStruggleMove && GetTickCount() - gStabAt < 250) {
        static float sx = 1.f, sy = 1.f, lastDx, lastDy; static int worseX, worseY; static DWORD tChk, lastSeen; float dx = gStabDX, dy = gStabDY;
        if (GetTickCount() - lastSeen > 3000) { sx = sy = 1.f; worseX = worseY = 0; tChk = 0; } lastSeen = GetTickCount();
        static float smx, smy, pvx, pvy; static DWORD tSm; if (GetTickCount() - tSm > 300) { smx = dx; smy = dy; pvx = dx; pvy = dy; } tSm = GetTickCount();
        static float vx, vy; static DWORD lastStab; if (gStabAt != lastStab) { lastStab = gStabAt; smx += (dx - smx) * 0.25f; smy += (dy - smy) * 0.25f; vx = smx - pvx; vy = smy - pvy; pvx = smx; pvy = smy; }
        dx = smx; dy = smy;
        auto pullD = [](float d, float v) { float o = d * 6.f + v * 30.f; if (o > 1.f) o = 1.f; if (o < -1.f) o = -1.f; if (fabsf(d) > 0.04f && fabsf(o) < 0.35f && o * d > 0) o = d < 0 ? -0.35f : 0.35f; if (fabsf(d) <= 0.008f) o = 0.f; return o; };
        if (gHeadFollowMove) { rxOut = pullD(dx, vx) * sx; ryOut = -pullD(dy, vy) * sy; }
        else { rxOut += pullD(dx, vx) * sx; ryOut += -pullD(dy, vy) * sy; } if (rxOut > 1.f) rxOut = 1.f; if (rxOut < -1.f) rxOut = -1.f; if (ryOut > 1.f) ryOut = 1.f; if (ryOut < -1.f) ryOut = -1.f;
        DWORD tn = GetTickCount(); if (tn - tChk > 200) { if (tChk) { if (fabsf(dx) > 0.02f && fabsf(dx) > fabsf(lastDx) + 0.01f) { if (++worseX >= (gHeadFollowMove ? 3 : 6) && fabsf(rx) < 0.2f) { sx = -sx; worseX = 0; Log("knife aim help: left-right turned round"); } } else worseX = 0;
            if (fabsf(dy) > 0.02f && fabsf(dy) > fabsf(lastDy) + 0.01f) { if (++worseY >= (gHeadFollowMove ? 3 : 6) && fabsf(ry) < 0.2f) { sy = -sy; worseY = 0; Log("knife aim help: up-down turned round"); } } else worseY = 0; } lastDx = dx; lastDy = dy; tChk = tn; } }
      g.sThumbRX = Ax(rxOut); g.sThumbRY = Ax(ryOut); }
    static DWORD manualAt; if (fabsf(ry) >= 0.2f) manualAt = GetTickCount();
    if (!menuMode && !gStruggleMove && gRigPitchOn && GetTickCount() - gRigPitchAt < 200 && fabsf(ry) < 0.2f) {
      float ramp = (GetTickCount() - manualAt) / 1500.f; if (ramp > 1.f) ramp = 1.f;
      static float signFoot = 1.f, signRig = 1.f, lastErr, lastHead; static int worse; static DWORD tChk; static bool active; float err = gRigPitchErr, head = gRigHeadPitch;
      bool onFoot = !(S && S->inRig);
      float& sign = onFoot ? signFoot : signRig;
      active = onFoot ? fabsf(err) > 1.5f : (active ? fabsf(err) > 1.f : fabsf(err) > 3.f);
      if (active) {
        float out = err * gRigPitchGain * sign; if (out > 0.6f) out = 0.6f; if (out < -0.6f) out = -0.6f; if (fabsf(out) < 0.25f) out = out < 0 ? -0.25f : 0.25f; out *= 0.3f + 0.7f * ramp;
        g.sThumbRY = Ax(out);
        DWORD tn = GetTickCount(); if (tn - tChk > 150) { bool headStill = onFoot || fabsf(head - lastHead) < 0.5f;
          static int good; static bool locked; if (!onFoot && !locked && tChk && headStill && fabsf(err) + 0.3f < fabsf(lastErr)) { if (++good >= 10) { locked = true; Log("Rig pitch: direction settled (%s)", sign > 0 ? "as expected" : "turned round"); } }
          if (tChk && headStill && !(locked && !onFoot) && fabsf(err) > fabsf(lastErr) + 0.3f) { if (++worse >= 3) { sign = -sign; worse = 0; good = 0; Log("Rig pitch: direction turned round"); } } else if (headStill) worse = 0;
          lastErr = err; lastHead = head; tChk = tn; }
      }
    }
    { static DWORD aDown; bool aNow = (b & BTN_A) != 0; if (aNow && !aDown) aDown = GetTickCount() | 1; if (!aNow) aDown = 0;
      bool turbo = gStruggleMove || gMashMove || (gQteMove && aNow && GetTickCount() - aDown > 250);
      if (aNow && (!turbo || ((GetTickCount() / 40) & 1))) w |= XINPUT_GAMEPAD_A; }
    if (b & BTN_B) w |= XINPUT_GAMEPAD_B;
    if (b & BTN_X) w |= XINPUT_GAMEPAD_X;
    if (b & BTN_Y) w |= XINPUT_GAMEPAD_Y;
    { static DWORD downAt, startUntil; static bool wasMenu, inZone; DWORD nowM = GetTickCount(); bool menuNow = (b & BTN_MENU) != 0;
      if (menuNow && !wasMenu) { downAt = nowM; inZone = gFastTravelZone; }
      DWORD longMs = S->mode == MODE_STEREO ? 1000 : 600;
      if (menuNow && (inZone || nowM - downAt >= longMs)) w |= XINPUT_GAMEPAD_BACK;
      if (!menuNow && wasMenu && !inZone && nowM - downAt < longMs) { DWORD held = nowM - downAt; bool play = S->mode == MODE_STEREO;
        if (!play || held >= 250) { startUntil = nowM + 120; Log("menu button: pressed %lu ms, sent as Start (pause)", held); }
        else Log("menu button: tap of %lu ms during play ignored (hold 0.25 s to pause)", held); }
      if ((int32_t)(nowM - startUntil) < 0) w |= XINPUT_GAMEPAD_START;
      wasMenu = menuNow; }
    if (r3 && !both) w |= XINPUT_GAMEPAD_RIGHT_THUMB;
    { static bool armed[2] = { true, true }, down[2]; static uint32_t lastMode = MODE_STEREO;
      if (S->mode != lastMode) { lastMode = S->mode; for (int h = 0; h < 2; h++) if (!down[h]) armed[h] = false; }
      for (int h = 0; h < 2; h++) { float q = S->squeeze[h];
        if (!armed[h] && q < 0.4f) armed[h] = true;
        bool want = armed[h] && (down[h] ? q > 0.6f : q > 0.95f);
        if (want && !down[h]) Log("%s grip pressed: grip %.2f, trigger %.2f", h ? "right" : "left", q, S->trigger[h]);
        down[h] = want; if (want) w |= h ? XINPUT_GAMEPAD_RIGHT_SHOULDER : XINPUT_GAMEPAD_LEFT_SHOULDER; } }
  }
  DWORD now = GetTickCount();
  if (gL3Was && !l3 && !gL3Chord && !r3) gL3Pulse = now;
  if (!l3 && !gL3Was) gL3Chord = false;
  if (!l3) { if (gL3Was == false) gL3Chord = false; }
  gL3Was = l3;
  if (now - gL3Pulse < 60) w |= XINPUT_GAMEPAD_LEFT_THUMB;
  if (menuMode && gPointerActive) { w &= ~(XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_RIGHT_THUMB); g.sThumbRX = 0; g.sThumbRY = 0; }
  g.wButtons = w;
  g.bLeftTrigger = (BYTE)(S->trigger[0] * 255);
  g.bRightTrigger = (menuMode && gPointerActive) ? 0 : (BYTE)(S->trigger[1] * 255);
  { static bool hold; if (gAnimMove) hold = true; else if (S->trigger[1] < 0.2f) hold = false; if (hold) g.bRightTrigger = 0; }
  { static DWORD onAt; static int lg; DWORD tn = GetTickCount();
    if (gHeadFollowMove && gStruggleMove && tn - gStabAt < 250 && fabsf(gStabDX) < 0.04f && fabsf(gStabDY) < 0.04f) { if (!onAt) { onAt = tn; if (lg++ < 10) Log("knife aim: on the weak point, right trigger pressed by the mod"); } if ((tn - onAt) % 400 < 150) g.bRightTrigger = 255; }
    else onAt = 0; }
  return ERROR_SUCCESS;
}
static DWORD WINAPI HkXSet(DWORD user, XINPUT_VIBRATION* v) {
  if (S && user == 0 && v) { S->rumble[0] = v->wLeftMotorSpeed / 65535.f; S->rumble[1] = v->wRightMotorSpeed / 65535.f; }
  return oXSet ? oXSet(user, v) : ERROR_SUCCESS;
}
static void HookXInput() {
  const wchar_t* names[] = { L"xinput1_3.dll", L"xinput1_4.dll", L"xinput9_1_0.dll" };
  for (auto n : names) {
    HMODULE m = GetModuleHandleW(n); if (!m && n == names[0]) m = LoadLibraryW(n);
    if (!m) continue;
    void* g = (void*)GetProcAddress(m, "XInputGetState"), *s = (void*)GetProcAddress(m, "XInputSetState");
    if (g && MH_CreateHook(g, (void*)HkXGet, (void**)&oXGet) == MH_OK) MH_EnableHook(g);
    if (s && MH_CreateHook(s, (void*)HkXSet, (void**)&oXSet) == MH_OK) MH_EnableHook(s);
    char a[64]; WideCharToMultiByte(CP_UTF8, 0, n, -1, a, 64, 0, 0); Log("XInput hooked in %s", a);
    break;
  }
}

static const int kVrResolutionPct = 135;
static std::wstring gCmdW; static std::string gCmdA;
static LPWSTR(WINAPI* oCmdW)(); static LPSTR(WINAPI* oCmdA)();
static LPWSTR WINAPI HkCmdW() { return (LPWSTR)gCmdW.c_str(); }
static LPSTR WINAPI HkCmdA() { return (LPSTR)gCmdA.c_str(); }
static std::map<HWND, WNDPROC> gOldProcs;
static LRESULT CALLBACK BigWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  auto it = gOldProcs.find(h);
  WNDPROC old = it != gOldProcs.end() ? it->second : DefWindowProcW;
  if (m == WM_SIZE && (w == SIZE_RESTORED || w == SIZE_MAXIMIZED)) l = MAKELPARAM(gBigW, gBigSide);
  static bool dragging; if (m == WM_ENTERSIZEMOVE) dragging = true; else if (m == WM_EXITSIZEMOVE) dragging = false;
  if (m == WM_EXITSIZEMOVE) gSmallMoved = true;
  if (h == gSmallWnd && gSmallW && !dragging && l) {
    if (m == WM_WINDOWPOSCHANGING) {
      LRESULT lr = CallWindowProcW(old, h, m, w, l);
      WINDOWPOS* wp = (WINDOWPOS*)l;
      if (!gSmallMoved) { wp->x = gSmallX; wp->y = gSmallY; wp->flags &= ~SWP_NOMOVE; }
      wp->cx = gSmallW; wp->cy = gSmallH; wp->flags &= ~SWP_NOSIZE;
      { static int n; if (n++ < 6) Log("window: position change held to %dx%d", wp->cx, wp->cy); }
      return lr;
    }
    if (m == WM_GETMINMAXINFO) { LRESULT lr = CallWindowProcW(old, h, m, w, l); MINMAXINFO* mm = (MINMAXINFO*)l; mm->ptMinTrackSize.x = 160; mm->ptMinTrackSize.y = 120; return lr; }
  }
  if (m >= WM_MOUSEFIRST && m <= WM_MBUTTONDBLCLK && oGCR) {
    if (gVirtOn) l = MAKELPARAM(gPtrCX, gPtrCY);
    RECT rc; if (oGCR(h, &rc) && rc.right > 0 && rc.bottom > 0) { int x = (short)LOWORD(l), y = (short)HIWORD(l); l = MAKELPARAM(x * gBigW / rc.right, y * gBigSide / rc.bottom); }
  }
  return CallWindowProcW(old, h, m, w, l);
}
static void BigWindow(HWND h) {
  if (!h || gOldProcs.count(h)) return;
  gOldProcs[h] = (WNDPROC)GetWindowLongPtrW(h, GWLP_WNDPROC);
  SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)BigWndProc);
  Log("window size reports fixed at %dx%d", gBigW, gBigSide);
}
typedef HWND(WINAPI* CWEW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID); static CWEW oCWEW;
static HWND WINAPI HkCWEW(DWORD ex, LPCWSTR c, LPCWSTR n, DWORD st, int x, int y, int w, int h, HWND p, HMENU me, HINSTANCE i, LPVOID lp) {
  HWND r = oCWEW(ex, c, n, st, x, y, w, h, p, me, i, lp);
  if (r && !p && !(st & WS_CHILD) && n && wcsstr(n, L"LostPlanet")) {
    bool first = !gBigWnd;
    BigWindow(r); if (!gBigWnd) gBigWnd = r;
    MONITORINFO mi{ sizeof mi };
    if (first && GetMonitorInfoW(MonitorFromWindow(r, MONITOR_DEFAULTTOPRIMARY), &mi)) {
      gSmallWnd = r;
      gSmallX = mi.rcWork.left; gSmallY = mi.rcWork.top; gSmallW = (mi.rcMonitor.right - mi.rcMonitor.left) / 2; gSmallH = (mi.rcMonitor.bottom - mi.rcMonitor.top) / 2;
      SetWindowPos(r, nullptr, gSmallX, gSmallY, gSmallW, gSmallH, SWP_NOZORDER | SWP_NOACTIVATE);
      Log("window: %dx%d", gSmallW, gSmallH);
    }
  }
  return r;
}
static BOOL WINAPI HkGCR(HWND h, LPRECT r) {
  if (h && r && gOldProcs.count(h)) { r->left = 0; r->top = 0; r->right = gBigW; r->bottom = gBigSide; return TRUE; }
  return oGCR(h, r);
}
typedef BOOL(WINAPI* STC)(HWND, LPPOINT); static STC oSTC;
static BOOL WINAPI HkSTC(HWND h, LPPOINT pt) {
  BOOL r = oSTC(h, pt);
  if (r && pt && h && gOldProcs.count(h) && oGCR) { RECT rc; if (oGCR(h, &rc) && rc.right > 0 && rc.bottom > 0) { pt->x = pt->x * gBigW / rc.right; pt->y = pt->y * gBigSide / rc.bottom; } }
  return r;
}
typedef BOOL(WINAPI* GCP)(LPPOINT); static GCP oGCP;
static BOOL WINAPI HkGCP(LPPOINT pt) { if (gVirtOn && pt) { pt->x = gVirtX; pt->y = gVirtY; return TRUE; } return oGCP(pt); }
typedef BOOL(WINAPI* GCI)(PCURSORINFO); static GCI oGCI;
static BOOL WINAPI HkGCI(PCURSORINFO ci) { BOOL r = oGCI(ci); if (r && ci && gVirtOn) { ci->ptScreenPos.x = gVirtX; ci->ptScreenPos.y = gVirtY; } return r; }
typedef BOOL(WINAPI* SPIW)(UINT, UINT, PVOID, UINT); static SPIW oSPIW;
static BOOL WINAPI HkSPIW(UINT a, UINT b, PVOID c, UINT d) {
  if (a == SPI_GETWORKAREA && c && gBigSide) { RECT* r = (RECT*)c; r->left = 0; r->top = 0; r->right = gBigW + 64; r->bottom = gBigSide + 64; return TRUE; }
  return oSPIW(a, b, c, d);
}
typedef int(WINAPI* GSM)(int); static GSM oGSM;
static int WINAPI HkGSM(int i) {
  if (gBigSide && (i == SM_CXSCREEN || i == SM_CXFULLSCREEN || i == SM_CXMAXTRACK)) return gBigW + 64;
  if (gBigSide && (i == SM_CYSCREEN || i == SM_CYFULLSCREEN || i == SM_CYMAXTRACK)) return gBigSide + 64;
  return oGSM(i);
}
static wchar_t gIni[MAX_PATH], gIniSaved[MAX_PATH];
static wchar_t gEng[MAX_PATH], gEngSaved[MAX_PATH];
static bool SetIniValue(std::string& s, const char* section, const char* key, const char* value) {
  size_t sec = s.find(section); if (sec == std::string::npos) return false;
  size_t end = s.find("\n[", sec + 1); if (end == std::string::npos) end = s.size();
  std::string k = std::string("\n") + key + "=";
  size_t at = s.find(k, sec); if (at == std::string::npos || at >= end) return false;
  size_t vs = at + k.size(), ve = s.find_first_of("\r\n", vs); if (ve == std::string::npos) ve = s.size();
  s.replace(vs, ve - vs, value);
  return true;
}
static bool ReadAll(const wchar_t* p, std::string& s) { FILE* f = _wfopen(p, L"rb"); if (!f) return false; char b[8192]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); return true; }
static void WriteAll(const wchar_t* p, const std::string& s) { FILE* f = _wfopen(p, L"wb"); if (f) { fwrite(s.data(), 1, s.size(), f); fclose(f); } }
static void WriteVrSettings() {
  std::string a, b;
  if (ReadAll(gIni, a) && !(a.size() >= 2 && (unsigned char)a[0] == 0xFF)) {
    int c = SetIniValue(a, "[SystemSettings]", "MotionBlur", "False") + SetIniValue(a, "[SystemSettings]", "DepthOfField", "False") + SetIniValue(a, "[SystemSettings]", "UseVsync", "False") + SetIniValue(a, "[SystemSettings]", "MaxAnisotropy", "16") + SetIniValue(a, "[SystemSettings]", "LensFlares", "False");
    c += SetIniValue(a, "[SystemSettings]", "AllowRadialBlur", "False");
    if (kMsaa) c += SetIniValue(a, "[SystemSettings]", "bAllowD3D9MSAA", "True") + SetIniValue(a, "[SystemSettings]", "MaxMultiSamples", "4");
    int sh = SetIniValue(a, "[SystemSettings]", "MaxShadowResolution", "768") + SetIniValue(a, "[SystemSettings]", "ShadowFilterQualityBias", "1") + SetIniValue(a, "[SystemSettings]", "MaxWholeSceneDominantShadowResolution", "1024");
    Log("VR settings: shadows one step lower (%d of 3)", sh);
    int t = 0; { static const char* const groups[] = { "World", "WorldNormalMap", "WorldSpecular", "Character", "CharacterNormalMap", "CharacterSpecular", "Weapon", "WeaponNormalMap", "WeaponSpecular", "Vehicle", "VehicleNormalMap", "VehicleSpecular" };
      for (const char* g : groups) { bool spec = strstr(g, "Specular") != nullptr; char key[64], val[160]; sprintf(key, "TEXTUREGROUP_%s", g);
        bool norm = strstr(g, "NormalMap") != nullptr, world = !strncmp(g, "World", 5);
        int bias = spec ? 2 : (world && norm ? 1 : 0), maxs = (spec || norm) ? 1024 : 2048;
        sprintf(val, "(MinLODSize=256,MaxLODSize=%d,LODBias=%d,MinMagFilter=%s,MipFilter=Linear,MipGenSettings=TMGS_SimpleAverage)", maxs, bias, spec ? "Linear" : "Aniso"); t += SetIniValue(a, "[SystemSettings]", key, val); } }
    WriteAll(gIni, a); Log("VR settings: blur and vsync off, texture filter 16, lens flares off (%d of 5), texture groups %d of 12", c, t);
  } else Log("VR settings: system settings not changed");
  if (ReadAll(gEng, b) && !(b.size() >= 2 && (unsigned char)b[0] == 0xFF)) {
    int c = SetIniValue(b, "[Engine.Engine]", "MaxSmoothedFrameRate", "130");
    int pool = 2000; if (FILE* fp = _wfopen(InDir(L"lp3vr-texturepool.txt").c_str(), L"r")) { int v = 0; if (fscanf(fp, "%d", &v) == 1 && v >= 256 && v <= 6000) pool = v; fclose(fp); }
    char pv[16]; sprintf(pv, "%d", pool); int p = SetIniValue(b, "[TextureStreaming]", "PoolSize", pv);
    WriteAll(gEng, b); Log("VR settings: frame cap 130 (%d of 1), texture memory %d MB (%d of 1)", c, pool, p);
  } else Log("VR settings: engine settings not changed");
}static void ApplyResolution() {
  FindFilmSize();
  Log("game priority above normal: %d", (int)SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS));
  { struct PPTS { ULONG Version, ControlMask, StateMask; } st{ 1, 0x1 | 0x4, 0 };
    typedef BOOL(WINAPI* SetPI)(HANDLE, int, LPVOID, DWORD); auto f = (SetPI)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    BOOL ok = f ? f(GetCurrentProcess(), 4 , &st, sizeof st) : FALSE; Log("game power throttling off: %d (error %lu)", (int)ok, ok ? 0 : GetLastError()); }
  if (SettingsPaths(gIni, gIniSaved, gEng, gEngSaved)) {
    if (GetFileAttributesW(gEngSaved) != INVALID_FILE_ATTRIBUTES) CopyFileW(gEngSaved, gEng, FALSE);
    CopyFileW(gEng, gEngSaved, FALSE);
    if (GetFileAttributesW(gIniSaved) != INVALID_FILE_ATTRIBUTES) { CopyFileW(gIniSaved, gIni, FALSE); Log("restored settings left over from an earlier run"); }
    BOOL copied = CopyFileW(gIni, gIniSaved, FALSE);
    Log("settings copy: %d", copied);
    if (copied) WriteVrSettings();
  }
  static const int kRefEyeLines = 2296, kRefLines = 1440;
  if (!Exists(L"lp3vr-nohost.enable")) {
    std::wstring exe = InDir(L"lp3vr-host.exe"); wchar_t cmd[512]; swprintf(cmd, 512, L"\"%s\" --probe", exe.c_str());
    STARTUPINFOW si{ sizeof si }; PROCESS_INFORMATION pi{}; DWORD t0 = GetTickCount();
    if (CreateProcessW(exe.c_str(), cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, gDir, &si, &pi)) {
      DWORD w = WaitForSingleObject(pi.hProcess, 4000), rc = 0; GetExitCodeProcess(pi.hProcess, &rc);
      if (w == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 5);
      Log("headset probe: %s, exit %lu after %lu ms", w == WAIT_TIMEOUT ? "timed out" : "done", rc, GetTickCount() - t0);
      CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    } else Log("headset probe failed to start: %lu", GetLastError());
  }
  int eyeH = 0; char fam[64] = "none";
  if (FILE* f = _wfopen(InData(L"headset.txt").c_str(), L"r")) { char ln[256]; while (fgets(ln, sizeof ln, f)) { sscanf(ln, "eyeHeight=%d", &eyeH); if (!strncmp(ln, "family=", 7)) { strncpy(fam, ln + 7, sizeof fam - 1); fam[strcspn(fam, "\r\n")] = 0; } } fclose(f); }
  int pct = kVrResolutionPct; int hz = 0; { wchar_t rp[MAX_PATH]; RefreshFile(rp, MAX_PATH); if (FILE* fr = _wfopen(rp, L"r")) { if (fscanf(fr, "%d", &hz) != 1) hz = 0; fclose(fr); } if (hz >= 110) pct = 110; Log("refresh rate chosen: %d Hz (0 = headset software) -> picture %d%%", hz, pct); }
  { int se = 0; if (FILE* fs = _wfopen(InData(L"sync-eyes.txt").c_str(), L"r")) { if (fscanf(fs, "%d", &se) != 1) se = 0; fclose(fs); }
    if (!(hz > 0 && hz <= 50)) { (void)se; pct = 120; Log("both eyes per step is on: game picture %d%%", pct); } }
  if (Exists(L"lp3vr-twoeyes.txt")) { int tp = 0; if (FILE* ft = _wfopen(InDir(L"lp3vr-twoeyes.txt").c_str(), L"r")) { if (fscanf(ft, "%d", &tp) != 1) tp = 0; fclose(ft); } pct = (tp >= 80 && tp <= 200) ? tp : 120; Log("both eyes per step: game picture %d%%", pct); }
  bool resAuto = false;
  { int rp = 0; if (FILE* fr2 = _wfopen(InDir(L"lp3vr-resolution.txt").c_str(), L"r")) { char rb[16] = {}; if (fgets(rb, sizeof rb, fr2)) { if (!_strnicmp(rb, "auto", 4)) resAuto = true; else rp = atoi(rb); } fclose(fr2); }
    if (rp >= 80 && rp <= 200) { pct = rp; Log("game picture from lp3vr-resolution.txt: %d%%", pct); } }
  int side = kRefLines * pct / 100; (void)kRefEyeLines;
  if (resAuto && eyeH >= 1080) { side = eyeH; Log("game picture automatic: %d lines like the eye images", side); }
  if (side < 1080) side = 1080; if (side > (int)LP3VR_MAXH) side = LP3VR_MAXH; side &= ~1;
  Log("headset: %s, eye images %d lines -> game picture %d lines", fam, eyeH, side);
  gLodBias = 0.f;
  if (FILE* f = _wfopen(InData(L"lod-bias.txt").c_str(), L"r")) { float v; if (fscanf(f, "%f", &v) == 1 && v >= -2.f && v <= 1.f) gLodBias = v; fclose(f); }
  Log("texture LOD bias %.2f", gLodBias);
  HMODULE kb = GetModuleHandleW(L"kernelbase.dll"); if (!kb) kb = GetModuleHandleW(L"kernel32.dll");
  void* gw = (void*)GetProcAddress(kb, "GetCommandLineW"), *ga = (void*)GetProcAddress(kb, "GetCommandLineA");
  wchar_t extra[96]; int wide = (side * 16 / 9) & ~1;
  swprintf(extra, 96, L" -windowed -ResX=%d -ResY=%d", wide, side);
  gCmdW = std::wstring(GetCommandLineW()) + extra;
  char ea[96]; WideCharToMultiByte(CP_ACP, 0, extra, -1, ea, 96, 0, 0);
  gCmdA = std::string(GetCommandLineA()) + ea;
  gBigSide = side; gBigW = wide;
  HMODULE u = LoadLibraryW(L"user32.dll");
  struct H { HMODULE m; const char* n; void* h; void** o; } hs[] = { {kb, "GetCommandLineW", (void*)HkCmdW, (void**)&oCmdW}, {kb, "GetCommandLineA", (void*)HkCmdA, (void**)&oCmdA}, {u, "CreateWindowExW", (void*)HkCWEW, (void**)&oCWEW}, {u, "GetClientRect", (void*)HkGCR, (void**)&oGCR}, {u, "ScreenToClient", (void*)HkSTC, (void**)&oSTC}, {u, "GetCursorPos", (void*)HkGCP, (void**)&oGCP}, {u, "GetCursorInfo", (void*)HkGCI, (void**)&oGCI}, {u, "SystemParametersInfoW", (void*)HkSPIW, (void**)&oSPIW}, {u, "GetSystemMetrics", (void*)HkGSM, (void**)&oGSM} };
  int ok = 0; for (auto& x : hs) { void* f = x.m ? (void*)GetProcAddress(x.m, x.n) : nullptr; if (f && MH_CreateHook(f, x.h, x.o) == MH_OK && MH_EnableHook(f) == MH_OK) ok++; else Log("%s not hooked", x.n); }
  Log("resolution %d%%: starting at %dx%d (%d/9 hooks)", pct, wide, side, ok);
}

static DWORD WINAPI ScanThread(void*) {
  while (gFrames < 30) Sleep(250);
  while (!gReflectOk && gScanTries <= 40) { TryReflection(); Sleep(2000); }
  Log("reflection %s after %d tries", gReflectOk ? "ready" : "NOT found", gScanTries);
  if (gReflectOk) InstallEngineHooks();
  bool test = Exists(L"lp3vr-test.enable");
  { std::wstring tp = InDir(L"lp3vr-test.enable"); char a[400]; WideCharToMultiByte(CP_UTF8, 0, tp.c_str(), -1, a, 400, 0, 0); DWORD at = GetFileAttributesW(tp.c_str()); Log("test hook %s: %s attrs 0x%lx error %lu", test ? "on" : "off", a, at, GetLastError()); }
  while (test) { TestCommands(); Sleep(100); }
  return 0;
}
static DWORD WINAPI InitThread(void*) {
  CreateThread(nullptr, 0, ScanThread, nullptr, 0, nullptr);
  HookXInput();
  OpenShared();
  if (!Exists(L"lp3vr-nohost.enable")) StartHost();
  return 0;
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) {
  if (why == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(h);
    GetModuleFileNameW(h, gDir, MAX_PATH); wchar_t* sl = wcsrchr(gDir, L'\\'); if (sl) sl[1] = 0;
    gLog = _wfopen(InData(L"lp3vr.log").c_str(), L"w");
    Log("LP3VR layer loaded in pid %lu", GetCurrentProcessId());
    gModBase = (uint8_t*)GetModuleHandleW(nullptr);
    gModSize = ((IMAGE_NT_HEADERS*)(gModBase + ((IMAGE_DOS_HEADER*)gModBase)->e_lfanew))->OptionalHeader.SizeOfImage;
    LoadPrefs();
    MH_Initialize();
    { void* t = nullptr; if (MH_CreateHookApi(L"kernel32", "QueryPerformanceCounter", (void*)HkQPC, &t) == MH_OK && t) { gRealQPC = (QPCFn)t; MH_EnableHook(MH_ALL_HOOKS); Log("game clock hook ready (synchronous eyes)"); } else Log("game clock hook failed: synchronous eyes not available"); }
    ApplyResolution();
    CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
  } else if (why == DLL_PROCESS_DETACH && gHostProc) { CloseHandle(gHostProc); }
  return TRUE;
}

