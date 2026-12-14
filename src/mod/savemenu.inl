// Lost Planet 3 VR - in-game save menu and on-screen hints (German / English).
#include <shlobj.h>
#include <algorithm>

static std::wstring SaveDataDir() { wchar_t p[MAX_PATH] = {}; if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, p))) return L""; return std::wstring(p) + L"\\My Games\\LostPlanetGame\\LostPlanetGame\\SaveData"; }
static std::wstring ModSaveDir() { wchar_t b[MAX_PATH] = {}; GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); std::wstring d = std::wstring(b) + L"\\LP3VR\\saves"; CreateDirectoryW((std::wstring(b) + L"\\LP3VR").c_str(), nullptr); CreateDirectoryW(d.c_str(), nullptr); return d; }
static ULONGLONG FileTime(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA a; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return 0; return ((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime; }

struct SaveEntry { std::wstring dir; std::wstring when, place, played; int slot = 0; bool autoKept = false; };
static std::vector<SaveEntry> gSaves;
static volatile bool gSaveUiOpen, gSaveUiDirty = true; static int gSavePage, gSaveConfirm, gSaveHover = -1; static DWORD gSaveConfirmT;
static std::wstring gSaveStatus; static DWORD gSaveStatusT;
static DWORD gSaveWaitUntil; static ULONGLONG gSavePre[3]; static std::wstring gSaveTarget;
static IDirect3DTexture9* gSaveTex; static IDirect3DTexture9* gSaveBtnTex; static int gSaveBtnHover = -1;
static IDirect3DTexture9* gSnapItemTex; static int gSnapItemDeg = -1, gSnapItemHover = -1; static IDirect3DTexture9* gRateItemTex; static int gRateItemHz = -1, gRateItemHover = -1;
static void DrawTexQuad(IDirect3DDevice9* d, IDirect3DTexture9* tex, float u0, float v0, float u1, float v1);
static void DrawTexQuadSkew(IDirect3DDevice9* d, IDirect3DTexture9* tex, float u0, float v0, float u1, float v1, float skew);
static float gQuadSkew;
static IDirect3DSurface9* gThumbRT; static DWORD gThumbAt; static bool gThumbHave;
static const UINT kPanW = 1280, kPanH = 800; static const float kPanU0 = 0.12f, kPanV0 = 0.08f, kPanU1 = 0.88f, kPanV1 = 0.92f;
static const float kSbU0 = 0.2818f, kSbV0 = 0.5094f, kSbU1 = 0.7190f, kSbV1 = 0.5557f;
static const UINT kSbW = 1148, kSbH = 70;
static const int kRows = 4;

static int gUiEn = -1;
static bool UiEn() {
  if (gUiEn >= 0) return gUiEn != 0;
  gUiEn = 1; std::wstring bin = InDir(L"");
  char o[8] = {}; if (FILE* f = _wfopen(InDir(L"lp3vr-language.txt").c_str(), L"r")) { if (fgets(o, sizeof o, f)) { if (!_strnicmp(o, "de", 2)) gUiEn = 0; else if (!_strnicmp(o, "en", 2)) gUiEn = 1; } fclose(f); if (o[0]) { Log("language: %s from lp3vr-language.txt", gUiEn ? "English" : "German"); return gUiEn != 0; } }
  std::wstring d = bin; for (int up = 0; up < 4 && !d.empty(); up++) { if (d.back() == L'\\') d.pop_back(); size_t s = d.find_last_of(L'\\'); if (s == std::wstring::npos) { d.clear(); break; } d.resize(s); }
  if (FILE* f = _wfopen((d + L"\\appmanifest_226720.acf").c_str(), L"r")) { char ln[256]; while (fgets(ln, sizeof ln, f)) { char* k = strstr(ln, "\"language\""); if (k && strstr(k + 10, "\"german\"")) { gUiEn = 0; break; } } fclose(f); }
  Log("language of the mod's texts: %s", gUiEn ? "English" : "German"); return gUiEn != 0;
}
static const wchar_t* Tx(const wchar_t* de, const wchar_t* en) { return UiEn() ? en : de; }
static void SaveStatus(const wchar_t* s) { gSaveStatus = s; gSaveStatusT = GetTickCount(); gSaveUiDirty = true; Log("save list: %ls", s); }

static void ParseDescription(const std::wstring& file, std::wstring& place, std::wstring& played) {
  place = L"?"; played = L"";
  FILE* f = _wfopen(file.c_str(), L"rb"); if (!f) return; std::string s; int c; while ((c = fgetc(f)) != EOF) if (c) s += (char)c; fclose(f);
  size_t p = s.find("WorldMap."); if (p != std::string::npos) { size_t e = s.find('>', p); std::string w = s.substr(p + 9, e == std::string::npos ? 20 : e - p - 9); place.assign(w.begin(), w.end()); }
  auto num = [&](const char* key) { size_t k = s.find(key); if (k == std::string::npos || k == 0) return -1; size_t b = k; while (b > 0 && isdigit((unsigned char)s[b - 1])) b--; return b < k ? atoi(s.substr(b, k - b).c_str()) : -1; };
  int h = num("<Strings:SPEngine.SPCheckpoint.Hours>"), m = num("<Strings:SPEngine.SPCheckpoint.Minutes>");
  if (h >= 0 || m >= 0) { wchar_t b[48]; _snwprintf(b, 48, Tx(L"Spielzeit %d Std %d Min", L"Played %d h %d min"), h < 0 ? 0 : h, m < 0 ? 0 : m); played = b; }
}
static void LoadSaveList() {
  gSaves.clear(); std::wstring root = ModSaveDir(); WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) { do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
      SaveEntry e; e.dir = root + L"\\" + fd.cFileName; if (!FileTime(e.dir + L"\\SPCheckpoint0.sav")) continue;
      FILE* f = _wfopen((e.dir + L"\\info.txt").c_str(), L"r"); if (f) { int sl = 0, au = 0; if (fscanf(f, "%d %d", &sl, &au) >= 1) { e.slot = sl; e.autoKept = au != 0; } fclose(f); }
      ParseDescription(e.dir + L"\\Description", e.place, e.played);
      ULONGLONG t = FileTime(e.dir + L"\\SPCheckpoint0.sav"); FILETIME ft{ (DWORD)t, (DWORD)(t >> 32) }, lt; SYSTEMTIME st; FileTimeToLocalFileTime(&ft, &lt); FileTimeToSystemTime(&lt, &st);
      wchar_t b[64]; if (UiEn()) _snwprintf(b, 64, L"%04d-%02d-%02d  %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute); else _snwprintf(b, 64, L"%02d.%02d.%04d  %02d:%02d", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute); e.when = b;
      gSaves.push_back(e); } while (FindNextFileW(h, &fd)); FindClose(h); }
  std::sort(gSaves.begin(), gSaves.end(), [](const SaveEntry& a, const SaveEntry& b) { return a.dir > b.dir; });
  int pages = ((int)gSaves.size() + kRows - 1) / kRows; if (gSavePage >= pages) gSavePage = pages ? pages - 1 : 0;
  gSaveUiDirty = true;
}
static std::wstring NewEntryDir(bool autoKept) { SYSTEMTIME st; GetLocalTime(&st); wchar_t b[64]; _snwprintf(b, 64, L"\\%04d%02d%02d-%02d%02d%02d%ls", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, autoKept ? L"-vor-dem-laden" : L""); return ModSaveDir() + b; }
static bool CopySlotTo(int slot, const std::wstring& dir, bool autoKept) {
  std::wstring src = SaveDataDir() + L"\\SaveSlot" + std::to_wstring(slot); CreateDirectoryW(dir.c_str(), nullptr);
  bool ok = CopyFileW((src + L"\\SPCheckpoint0.sav").c_str(), (dir + L"\\SPCheckpoint0.sav").c_str(), FALSE) && CopyFileW((src + L"\\Description").c_str(), (dir + L"\\Description").c_str(), FALSE);
  FILE* f = _wfopen((dir + L"\\info.txt").c_str(), L"w"); if (f) { fprintf(f, "%d %d\n", slot, autoKept ? 1 : 0); fclose(f); }
  return ok;
}
static void ThumbTick(IDirect3DDevice9* d) {
  if (!S || S->mode != MODE_STEREO) return; DWORD now = GetTickCount(); if (now - gThumbAt < 2000) return; gThumbAt = now;
  if (!gThumbRT && FAILED(d->CreateRenderTarget(320, 180, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &gThumbRT, nullptr))) { gThumbRT = nullptr; return; }
  IDirect3DSurface9* bb = nullptr; if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
  D3DSURFACE_DESC bd; bb->GetDesc(&bd); RECT src{ (LONG)(bd.Width * 0.22f), (LONG)(bd.Height * 0.12f), (LONG)(bd.Width * 0.78f), (LONG)(bd.Height * 0.88f) };
  if (SUCCEEDED(d->StretchRect(bb, &src, gThumbRT, nullptr, D3DTEXF_LINEAR))) gThumbHave = true; bb->Release();
}
static void WriteThumb(IDirect3DDevice9* d, const std::wstring& file) {
  if (!gThumbRT || !gThumbHave) return; IDirect3DSurface9* sys = nullptr;
  if (FAILED(d->CreateOffscreenPlainSurface(320, 180, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || !sys) return;
  if (SUCCEEDED(d->GetRenderTargetData(gThumbRT, sys))) { D3DLOCKED_RECT lr; if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
      FILE* f = _wfopen(file.c_str(), L"wb"); if (f) { BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{}; ih.biSize = sizeof ih; ih.biWidth = 320; ih.biHeight = -180; ih.biPlanes = 1; ih.biBitCount = 32;
        fh.bfType = 0x4d42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + 320 * 180 * 4; fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
        for (int y = 0; y < 180; y++) fwrite((uint8_t*)lr.pBits + y * lr.Pitch, 4, 320, f); fclose(f); }
      sys->UnlockRect(); } }
  sys->Release();
}
static IDirect3DTexture9* gHintTex; static IDirect3DTexture9* gForceTex;
static void FreeSaveMenu() { if (gHintTex) { gHintTex->Release(); gHintTex = nullptr; } if (gForceTex) { gForceTex->Release(); gForceTex = nullptr; } if (gSnapItemTex) { gSnapItemTex->Release(); gSnapItemTex = nullptr; } gSnapItemDeg = -1; if (gRateItemTex) { gRateItemTex->Release(); gRateItemTex = nullptr; } gRateItemHz = -1; if (gSaveTex) { gSaveTex->Release(); gSaveTex = nullptr; } if (gSaveBtnTex) { gSaveBtnTex->Release(); gSaveBtnTex = nullptr; } if (gThumbRT) { gThumbRT->Release(); gThumbRT = nullptr; } gThumbHave = false; gSaveUiDirty = true; gSaveBtnHover = -1; }

static RECT RcNew() { return { 700, 24, 1000, 84 }; } static RECT RcClose() { return { 1020, 24, 1240, 84 }; }
static RECT RcPrev() { return { 40, 736, 260, 790 }; } static RECT RcNext() { return { 1020, 736, 1240, 790 }; }
static RECT RcRow(int r) { int y = 130 + r * 150; return { 40, y, 1240, y + 140 }; }
static RECT RcRowBtn(int r, int k) { RECT rr = RcRow(r); int x0[3] = { 700, 845, 1095 }, x1[3] = { 830, 1080, 1230 }; return { x0[k], rr.top + 40, x1[k], rr.top + 100 }; }
static RECT RcRowPic(int r) { RECT rr = RcRow(r); return { rr.left + 8, rr.top + 6, rr.left + 8 + 228, rr.top + 6 + 128 }; }
static bool In(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
static int PanelHit(float u, float v) {
  if (u < kPanU0 || u > kPanU1 || v < kPanV0 || v > kPanV1) return -1;
  int x = (int)((u - kPanU0) / (kPanU1 - kPanU0) * kPanW), y = (int)((v - kPanV0) / (kPanV1 - kPanV0) * kPanH);
  if (In(RcNew(), x, y)) return 1; if (In(RcClose(), x, y)) return 2; if (In(RcPrev(), x, y)) return 3; if (In(RcNext(), x, y)) return 4;
  for (int r = 0; r < kRows; r++) { int i = gSavePage * kRows + r; if (i >= (int)gSaves.size()) break; for (int k = 0; k < 3; k++) if (In(RcRowBtn(r, k), x, y)) return 10 * (k + 1) + r; if (In(RcRowPic(r), x, y)) return 10 + r; }
  return 0;
}
static void GdiButton(HDC dc, RECT r, const wchar_t* t, bool hover, bool warn, HFONT f) {
  HBRUSH fill = CreateSolidBrush(warn ? RGB(120, 30, 24) : RGB(22, 58, 64)); FillRect(dc, &r, fill); DeleteObject(fill);
  HBRUSH br = CreateSolidBrush(hover ? RGB(240, 170, 60) : RGB(70, 190, 200)); RECT e = r; FrameRect(dc, &e, br); InflateRect(&e, -1, -1); FrameRect(dc, &e, br); DeleteObject(br);
  SelectObject(dc, f); SetTextColor(dc, RGB(235, 240, 240)); DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static bool UploadDib(IDirect3DDevice9* d, IDirect3DTexture9*& tex, UINT w, UINT h, const void* bits, uint8_t alpha) {
  if (!tex && FAILED(d->CreateTexture(w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr))) { tex = nullptr; return false; }
  D3DLOCKED_RECT lr; if (FAILED(tex->LockRect(0, &lr, nullptr, D3DLOCK_DISCARD))) return false;
  for (UINT y = 0; y < h; y++) { const uint32_t* s = (const uint32_t*)bits + y * w; uint32_t* o = (uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch); for (UINT x = 0; x < w; x++) o[x] = (s[x] & 0xffffff) | ((uint32_t)alpha << 24); }
  tex->UnlockRect(0); return true;
}
static void BuildSavePanel(IDirect3DDevice9* d) {
  BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = kPanW; bi.bmiHeader.biHeight = -(LONG)kPanH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); if (!bm) { DeleteDC(dc); return; }
  HGDIOBJ oldB = SelectObject(dc, bm); SetBkMode(dc, TRANSPARENT); SetStretchBltMode(dc, HALFTONE);
  RECT all{ 0, 0, (LONG)kPanW, (LONG)kPanH }; HBRUSH bg = CreateSolidBrush(RGB(12, 16, 20)); FillRect(dc, &all, bg); DeleteObject(bg);
  HBRUSH bd = CreateSolidBrush(RGB(70, 190, 200)); for (int k = 0; k < 3; k++) { RECT e = all; InflateRect(&e, -k, -k); FrameRect(dc, &e, bd); } DeleteObject(bd);
  HFONT fT = CreateFontW(-46, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift");
  HFONT fB = CreateFontW(-28, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift Condensed");
  HFONT fR = CreateFontW(-30, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift Condensed");
  HFONT fS = CreateFontW(-25, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift Condensed");
  HGDIOBJ oldF = SelectObject(dc, fT); SetTextColor(dc, RGB(235, 240, 240)); RECT tr{ 40, 20, 690, 90 }; DrawTextW(dc, Tx(L"SPIELSTÄNDE", L"SAVES"), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  bool waiting = gSaveWaitUntil != 0; DWORD now = GetTickCount(); bool conf = gSaveConfirm && now - gSaveConfirmT < 4000;
  GdiButton(dc, RcNew(), waiting ? Tx(L"SPEICHERT …", L"SAVING …") : Tx(L"NEU SPEICHERN", L"NEW SAVE"), gSaveHover == 1, false, fB);
  GdiButton(dc, RcClose(), Tx(L"SCHLIESSEN", L"CLOSE"), gSaveHover == 2, false, fB);
  SelectObject(dc, fS); SetTextColor(dc, RGB(240, 170, 60)); RECT sr{ 40, 88, 1240, 124 };
  if (!gSaveStatus.empty() && now - gSaveStatusT < 8000) DrawTextW(dc, gSaveStatus.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  int pages = ((int)gSaves.size() + kRows - 1) / kRows;
  if (gSaves.empty()) { SelectObject(dc, fR); SetTextColor(dc, RGB(170, 180, 185)); RECT er{ 40, 300, 1240, 400 }; DrawTextW(dc, Tx(L"Noch keine Spielstände. NEU SPEICHERN legt einen an der jetzigen Stelle an.", L"No saves yet. NEW SAVE creates one at the current place."), -1, &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
  for (int r = 0; r < kRows; r++) { int i = gSavePage * kRows + r; if (i >= (int)gSaves.size()) break; const SaveEntry& e = gSaves[i]; RECT rr = RcRow(r);
    HBRUSH rb = CreateSolidBrush(RGB(20, 30, 36)); FillRect(dc, &rr, rb); DeleteObject(rb);
    HBITMAP th = (HBITMAP)LoadImageW(nullptr, (e.dir + L"\\thumb.bmp").c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    RECT ir = RcRowPic(r);
    if (th) { HDC td = CreateCompatibleDC(dc); HGDIOBJ ob = SelectObject(td, th); StretchBlt(dc, ir.left, ir.top, 228, 128, td, 0, 0, 320, 180, SRCCOPY); SelectObject(td, ob); DeleteDC(td); DeleteObject(th); }
    else { HBRUSH nb = CreateSolidBrush(RGB(40, 48, 54)); FillRect(dc, &ir, nb); DeleteObject(nb); }
    if (gSaveHover == 10 + r) { HBRUSH hb = CreateSolidBrush(RGB(240, 170, 60)); RECT e = ir; for (int k = 0; k < 3; k++) { FrameRect(dc, &e, hb); InflateRect(&e, -1, -1); } DeleteObject(hb); }
    SelectObject(dc, fR); SetTextColor(dc, RGB(235, 240, 240)); RECT t1{ rr.left + 260, rr.top + 14, 690, rr.top + 56 }; DrawTextW(dc, e.when.c_str(), -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, fS); SetTextColor(dc, RGB(170, 200, 205)); std::wstring l2 = e.place + (e.played.empty() ? L"" : L"  ·  " + e.played);
    RECT t2{ rr.left + 260, rr.top + 58, 690, rr.top + 92 }; DrawTextW(dc, l2.c_str(), -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (e.autoKept) { RECT t3{ rr.left + 260, rr.top + 94, 690, rr.top + 128 }; SetTextColor(dc, RGB(150, 150, 150)); DrawTextW(dc, Tx(L"vor dem letzten Laden automatisch behalten", L"kept automatically before the last load"), -1, &t3, DT_LEFT | DT_VCENTER | DT_SINGLELINE); }
    const wchar_t* lab[3] = { Tx(L"LADEN", L"LOAD"), Tx(L"ÜBERSCHREIBEN", L"OVERWRITE"), Tx(L"LÖSCHEN", L"DELETE") };
    for (int k = 0; k < 3; k++) { int id = 10 * (k + 1) + r; bool c = conf && gSaveConfirm == id; GdiButton(dc, RcRowBtn(r, k), c ? Tx(L"SICHER?", L"SURE?") : lab[k], gSaveHover == id, c, fB); } }
  if (pages > 1) { if (gSavePage > 0) GdiButton(dc, RcPrev(), Tx(L"◀  ZURÜCK", L"◀  BACK"), gSaveHover == 3, false, fB); if (gSavePage < pages - 1) GdiButton(dc, RcNext(), Tx(L"WEITER  ▶", L"NEXT  ▶"), gSaveHover == 4, false, fB);
    wchar_t pg[32]; _snwprintf(pg, 32, Tx(L"Seite %d von %d", L"Page %d of %d"), gSavePage + 1, pages); SelectObject(dc, fS); SetTextColor(dc, RGB(170, 180, 185)); RECT pr{ 300, 736, 980, 790 }; DrawTextW(dc, pg, -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
  GdiFlush(); UploadDib(d, gSaveTex, kPanW, kPanH, bits, 245);
  SelectObject(dc, oldF); DeleteObject(fT); DeleteObject(fB); DeleteObject(fR); DeleteObject(fS); SelectObject(dc, oldB); DeleteObject(bm); DeleteDC(dc);
  gSaveUiDirty = false;
}
static void BuildMenuItem(IDirect3DDevice9* d, IDirect3DTexture9*& tex, const wchar_t* text, bool sel) {
  const UINT W = kSbW, H = kSbH; BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -(LONG)H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); if (!bm) { DeleteDC(dc); return; }
  HGDIOBJ oldB = SelectObject(dc, bm); SetBkMode(dc, TRANSPARENT);
  const COLORREF key = RGB(255, 0, 255); RECT all{ 0, 0, (LONG)W, (LONG)H }; HBRUSH kb = CreateSolidBrush(key); FillRect(dc, &all, kb); DeleteObject(kb);
  COLORREF fill = sel ? RGB(6, 149, 160) : RGB(13, 76, 82), edge = sel ? RGB(40, 190, 200) : RGB(26, 104, 112);
  HBRUSH fb = CreateSolidBrush(fill); HPEN pe = CreatePen(PS_SOLID, 3, edge); HGDIOBJ ob = SelectObject(dc, fb), op = SelectObject(dc, pe);
  RoundRect(dc, 40, 1, W - 1, H - 1, 34, 34);
  { HGDIOBJ np = SelectObject(dc, GetStockObject(NULL_PEN)); Rectangle(dc, 40, 3, 121, H - 2); SelectObject(dc, pe); MoveToEx(dc, 40, 2, nullptr); LineTo(dc, 120, 2); MoveToEx(dc, 40, H - 3, nullptr); LineTo(dc, 120, H - 3); SelectObject(dc, np); SelectObject(dc, pe); }
  COLORREF ifill = sel ? RGB(196, 28, 28) : RGB(18, 92, 100), iedge = sel ? RGB(255, 90, 80) : RGB(48, 150, 160);
  HBRUSH ib = CreateSolidBrush(ifill); HPEN ip = CreatePen(PS_SOLID, 4, iedge); SelectObject(dc, ib); SelectObject(dc, ip); RoundRect(dc, 2, 2, 72, H - 2, 12, 12);
  COLORREF cv = sel ? RGB(255, 255, 255) : RGB(110, 170, 176); HBRUSH cb = CreateSolidBrush(cv); HPEN cp = CreatePen(PS_SOLID, 1, cv); SelectObject(dc, cb); SelectObject(dc, cp);
  POINT ch[6] = { { 28, 20 }, { 38, 20 }, { 48, 35 }, { 38, 50 }, { 28, 50 }, { 38, 35 } }; Polygon(dc, ch, 6);
  SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(fb); DeleteObject(pe); DeleteObject(ib); DeleteObject(ip); DeleteObject(cb); DeleteObject(cp);
  HFONT f = CreateFontW(-50, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift Condensed"); HGDIOBJ oldF = SelectObject(dc, f);
  SetTextCharacterExtra(dc, 2); SetTextColor(dc, sel ? RGB(255, 255, 255) : RGB(7, 158, 169)); RECT tr{ 92, 0, (LONG)W - 30, (LONG)H }; DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  GdiFlush();
  if (tex || SUCCEEDED(d->CreateTexture(W, H, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr))) {
    D3DLOCKED_RECT lr; if (tex && SUCCEEDED(tex->LockRect(0, &lr, nullptr, D3DLOCK_DISCARD))) {
      for (UINT y = 0; y < H; y++) { const uint32_t* s = (const uint32_t*)bits + y * W; uint32_t* o = (uint32_t*)((uint8_t*)lr.pBits + y * lr.Pitch);
        for (UINT x = 0; x < W; x++) { uint32_t c = s[x] & 0xffffff; o[x] = c == 0xff00ff ? 0 : (c | 0xff000000u); } }
      tex->UnlockRect(0); } } else tex = nullptr;
  SelectObject(dc, oldF); DeleteObject(f); SelectObject(dc, oldB); DeleteObject(bm); DeleteDC(dc);
}
static void DrawItemAnimated(IDirect3DDevice9* d, IDirect3DTexture9* tex, float u0, float v0, float u1, float v1, bool hover, float& k, DWORD& tLast) {
  DWORD now = GetTickCount(); float dt = tLast ? (now - tLast) / 120.f : 1.f; tLast = now; if (dt > 1.f) dt = 1.f;
  k += ((hover ? 1.f : 0.f) - k) * dt; if (k < 0.01f) k = 0.f;
  float g = 0.02f * k, w = u1 - u0, h = v1 - v0, du = w * g * 0.5f, dv = h * g * 0.9f, shift = -w * 0.004f * k;
  DrawTexQuad(d, tex, u0 - du + shift, v0 - dv, u1 + du + shift, v1 + dv);
}
static void BuildSaveButton(IDirect3DDevice9* d, bool hover) { BuildMenuItem(d, gSaveBtnTex, Tx(L"SPIELST\u00C4NDE", L"SAVES"), hover); gSaveBtnHover = hover; }
static void DrawSnapItem(IDirect3DDevice9* d) {
  if (!gBtnShown) return; bool hover = S->ptrHit && BtnHit(S->ptrU, S->ptrV); int deg = gSnapDeg;
  if (!gSnapItemTex || deg != gSnapItemDeg || (int)hover != gSnapItemHover) { wchar_t t[64]; if (deg) _snwprintf(t, 64, Tx(L"DREHEN IN SCHRITTEN: %d\u00B0", L"SNAP TURN: %d\u00B0"), deg); else wcscpy(t, Tx(L"DREHEN IN SCHRITTEN: AUS", L"SNAP TURN: OFF")); BuildMenuItem(d, gSnapItemTex, t, hover); gSnapItemDeg = deg; gSnapItemHover = hover; }
  if (gSnapItemTex) DrawTexQuadSkew(d, gSnapItemTex, kBtnU0, kBtnV0, kBtnU1, kBtnV1, 0.0024f);
}
static float RateV0() { return kBtnV0 + (kBtnV1 - kBtnV0) * 1.25f; }
static float RateV1() { return RateV0() + (kBtnV1 - kBtnV0); }
static bool RateShown() { return gBtnShown && S && S->refreshCount > 1; }
static bool RateHit(float u, float v) { return RateShown() && u >= kBtnU0 && u <= kBtnU1 && v >= RateV0() && v <= RateV1(); }
static void DrawRateItem(IDirect3DDevice9* d) {
  if (S) S->refreshWant = (uint32_t)gRefreshHz;
  if (!RateShown()) return; bool hover = S->ptrHit && RateHit(S->ptrU, S->ptrV); int hz = gRefreshHz;
  if (!gRateItemTex || hz != gRateItemHz || (int)hover != gRateItemHover) { wchar_t t[64]; if (hz) _snwprintf(t, 64, Tx(L"BILDRATE: %d HZ", L"REFRESH RATE: %d HZ"), hz); else wcscpy(t, Tx(L"BILDRATE: STANDARD", L"REFRESH RATE: DEFAULT")); BuildMenuItem(d, gRateItemTex, t, hover); gRateItemHz = hz; gRateItemHover = hover; }
  if (gRateItemTex) DrawTexQuadSkew(d, gRateItemTex, kBtnU0, RateV0(), kBtnU1, RateV1(), 0.0024f);
}static void DrawTexQuad(IDirect3DDevice9* d, IDirect3DTexture9* tex, float u0, float v0, float u1, float v1) {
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
    d->SetTexture(0, tex); d->SetTexture(1, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0); d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE); d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE); d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP); d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    float x0 = u0 * bd.Width - 0.5f, x1 = u1 * bd.Width - 0.5f, y0 = v0 * bd.Height - 0.5f, y1 = v1 * bd.Height - 0.5f;
    float sk = gQuadSkew * bd.Width;
    struct V { float x, y, z, w, u, v; } q[4] = { { x0 - sk, y0, 0, 1, 0, 0 }, { x1, y0, 0, 1, 1, 0 }, { x0 + sk, y1, 0, 1, 0, 1 }, { x1, y1, 0, 1, 1, 1 } };
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    d->EndScene();
  }
  if (oldRT) { d->SetRenderTarget(0, oldRT); oldRT->Release(); }
  sb->Apply(); sb->Release(); bb->Release();
}
static void DrawTexQuadSkew(IDirect3DDevice9* d, IDirect3DTexture9* tex, float u0, float v0, float u1, float v1, float skew) { gQuadSkew = skew * 0.5f; DrawTexQuad(d, tex, u0, v0, u1, v1); gQuadSkew = 0.f; }
static bool SaveBtnShown() { return S && S->mode == MODE_SCREEN && gInPause && gPauseMenuUp && gPauseOnTop && !gOptView && !gSaveUiOpen; }
static bool SaveBtnHit(float u, float v) { return SaveBtnShown() && u >= kSbU0 && u <= kSbU1 && v >= kSbV0 && v <= kSbV1; }
static int ActiveSlot() { int best = 0; ULONGLONG bt = 0; for (int s = 0; s < 3; s++) { ULONGLONG t = FileTime(SaveDataDir() + L"\\SaveSlot" + std::to_wstring(s) + L"\\SPCheckpoint0.sav"); if (t > bt) { bt = t; best = s; } } return best; }
static void StartSave(const std::wstring& target) {
  if (gSaveWaitUntil) return;
  for (int s = 0; s < 3; s++) gSavePre[s] = FileTime(SaveDataDir() + L"\\SaveSlot" + std::to_wstring(s) + L"\\SPCheckpoint0.sav");
  gSaveTarget = target; gSaveWaitUntil = GetTickCount() + 6000; gPendSaveSlot = -1; SaveStatus(Tx(L"Speichert …", L"Saving …"));
}
static void DoLoad(const SaveEntry& e) {
  int slot = e.slot; std::wstring dst = SaveDataDir() + L"\\SaveSlot" + std::to_wstring(slot);
  bool ok = CopyFileW((e.dir + L"\\SPCheckpoint0.sav").c_str(), (dst + L"\\SPCheckpoint0.sav").c_str(), FALSE) && CopyFileW((e.dir + L"\\Description").c_str(), (dst + L"\\Description").c_str(), FALSE);
  if (!ok) { SaveStatus(Tx(L"Laden ging nicht: Dateien konnten nicht kopiert werden", L"Loading failed: the files could not be copied")); LoadSaveList(); return; }
  Log("save list: loading %ls into slot %d", e.dir.substr(e.dir.find_last_of(L'\\') + 1).c_str(), slot);  gLoadSlot = slot; gPendLoad = true; gPauseMenuUp = false; gSaveUiOpen = false; gSaveConfirm = 0; LoadSaveList();
}
static void SaveClick(float u, float v) {
  int id = PanelHit(u, v); DWORD now = GetTickCount();
  if (id <= 0) return;
  if (id == 2) { gSaveUiOpen = false; gSaveConfirm = 0; Log("save list closed"); return; }
  if (id == 1) { StartSave(L""); return; }
  int pages = ((int)gSaves.size() + kRows - 1) / kRows;
  if (id == 3 && gSavePage > 0) { gSavePage--; gSaveConfirm = 0; gSaveUiDirty = true; return; }
  if (id == 4 && gSavePage < pages - 1) { gSavePage++; gSaveConfirm = 0; gSaveUiDirty = true; return; }
  if (id >= 10) { int r = id % 10, k = id / 10 - 1, i = gSavePage * kRows + r; if (i >= (int)gSaves.size()) return;
    if (k == 2 && (gSaveConfirm != id || now - gSaveConfirmT > 4000)) { gSaveConfirm = id; gSaveConfirmT = now; gSaveUiDirty = true; return; }
    gSaveConfirm = 0; SaveEntry e = gSaves[i];
    if (k == 0) DoLoad(e);
    else if (k == 1) StartSave(e.dir);
    else { DeleteFileW((e.dir + L"\\SPCheckpoint0.sav").c_str()); DeleteFileW((e.dir + L"\\Description").c_str()); DeleteFileW((e.dir + L"\\thumb.bmp").c_str()); DeleteFileW((e.dir + L"\\info.txt").c_str()); RemoveDirectoryW(e.dir.c_str()); SaveStatus(Tx(L"Gelöscht", L"Deleted")); LoadSaveList(); }
    gSaveUiDirty = true; }
}
static void DrawSceneHint(IDirect3DDevice9* d) {
  if (!S || S->mode != MODE_SCREEN || gInPause || gMenuOpen) return;
  if (gForceScreen && !gSceneHint) { if (!gForceTex) BuildMenuItem(d, gForceTex, Tx(L"LEINWAND: BEIDE STICKS 3 SEK. HALTEN = 3D", L"SCREEN: HOLD BOTH STICKS 3 SEC = 3D"), false); if (gForceTex) DrawTexQuad(d, gForceTex, 0.2f, 0.03f, 0.8f, 0.091f); return; }
  if (!gSceneHint) return;
  if (!gHintTex) BuildMenuItem(d, gHintTex, Tx(L"SZENE VORBEI? RECHTER TRIGGER: 3D", L"SCENE OVER? RIGHT TRIGGER: 3D"), false);
  if (gHintTex) DrawTexQuad(d, gHintTex, 0.22f, 0.03f, 0.78f, 0.091f);
}
static void SaveMenuFrame(IDirect3DDevice9* d) {
  DrawSceneHint(d);
  ThumbTick(d);
  DrawSnapItem(d); DrawRateItem(d);
  DWORD now = GetTickCount();
  if (gSaveWaitUntil) {
    int got = -1; for (int s = 0; s < 3; s++) { ULONGLONG t = FileTime(SaveDataDir() + L"\\SaveSlot" + std::to_wstring(s) + L"\\SPCheckpoint0.sav"); if (t > gSavePre[s]) got = s; }
    if (got >= 0) { Sleep(30);
      bool over = !gSaveTarget.empty(); std::wstring dir = over ? gSaveTarget : NewEntryDir(false);
      bool ok = CopySlotTo(got, dir, false); WriteThumb(d, dir + L"\\thumb.bmp"); gSaveWaitUntil = 0;
      SaveStatus(ok ? (over ? Tx(L"Überschrieben", L"Overwritten") : Tx(L"Gespeichert", L"Saved")) : Tx(L"Speichern ging nicht: Dateien konnten nicht kopiert werden", L"Saving failed: the files could not be copied")); if (!over) gSavePage = 0; LoadSaveList(); }
    else if ((int32_t)(now - gSaveWaitUntil) > 0) { gSaveWaitUntil = 0; SaveStatus(Tx(L"Das Spiel hat hier nicht gespeichert (etwa im Kampf oder in einer Szene). Bitte woanders versuchen.", L"The game did not save here (for example in a fight or a scene). Please try somewhere else.")); }
  }
  if (gSaveUiOpen && (!S || S->mode != MODE_SCREEN || !gInPause)) { gSaveUiOpen = false; gSaveConfirm = 0; }
  if (SaveBtnShown()) { bool hover = S->ptrHit && SaveBtnHit(S->ptrU, S->ptrV); if (!gSaveBtnTex || (int)hover != gSaveBtnHover) BuildSaveButton(d, hover); if (gSaveBtnTex) DrawTexQuadSkew(d, gSaveBtnTex, kSbU0, kSbV0, kSbU1, kSbV1, 0.0024f); }
  if (gSaveUiOpen) {
    int h = S->ptrHit ? PanelHit(S->ptrU, S->ptrV) : -1; if (h != gSaveHover) { gSaveHover = h; gSaveUiDirty = true; }
    if (gSaveConfirm && now - gSaveConfirmT > 4000) { gSaveConfirm = 0; gSaveUiDirty = true; }
    static DWORD lastBuild; if (gSaveUiDirty || !gSaveTex || (now - lastBuild > 1000 && (gSaveWaitUntil || now - gSaveStatusT < 9000))) { BuildSavePanel(d); lastBuild = now; }
    if (gSaveTex) DrawTexQuad(d, gSaveTex, kPanU0, kPanV0, kPanU1, kPanV1);
  }
}
static bool SaveMenuClick(float u, float v) {
  if (gSaveUiOpen) { SaveClick(u, v); return true; }
  if (SaveBtnHit(u, v)) { gSaveUiOpen = true; gSaveConfirm = 0; gSavePage = 0; LoadSaveList(); Log("save list opened, %d entries", (int)gSaves.size()); return true; }
  return false;
}

