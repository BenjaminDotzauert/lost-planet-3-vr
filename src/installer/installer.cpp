// Lost Planet 3 VR - installer (Windows GUI, English / German): installs and removes the mod in the Steam game folder.
#include <windows.h>
#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <string>
#include <vector>
#include <objidl.h>
#include <gdiplus.h>

enum { RES_D3D9 = 101, RES_HOST = 102, RES_LOADER = 103 };
struct ModFile { int res; const wchar_t* name; };
static const ModFile kFiles[] = { { RES_D3D9, L"d3d9.dll" }, { RES_HOST, L"lp3vr-host.exe" }, { RES_LOADER, L"openxr_loader.dll" } };
static const wchar_t* kBackup = L"d3d9.dll.lp3vr-backup";
static const char* kOurMark = "LP3VR layer loaded";

static std::wstring gGame;
static bool gEn = true;
static const wchar_t* T(const wchar_t* de, const wchar_t* en) { return gEn ? en : de; }
static void LoadLang() { wchar_t v[8] = {}; DWORD sz = sizeof v; if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\LP3VR", L"InstallerLanguage", RRF_RT_REG_SZ, nullptr, v, &sz) == ERROR_SUCCESS) gEn = _wcsicmp(v, L"de") != 0; }
static void SaveLang() { HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LP3VR", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) { const wchar_t* v = gEn ? L"en" : L"de"; RegSetValueExW(k, L"InstallerLanguage", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v) + 1) * sizeof(wchar_t))); RegCloseKey(k); } }
static HWND gWnd, gStatus, gPath, gInstall, gRemove, gStart, gRes, gResText, gBrowse, gClose, gNote, gScheme2, gLogs, gLang, gAuto, gHand, gSticks; static bool gResAuto, gWeaponLeft, gSticksSwap; static HBRUSH gResBrush;
static int ReadRes(const std::wstring& game) { int v = 0; char b[16] = {}; if (FILE* f = _wfopen((game + L"\\Binaries\\Win32\\lp3vr-resolution.txt").c_str(), L"r")) { if (fgets(b, sizeof b, f)) { if (!_strnicmp(b, "auto", 4)) v = -1; else v = atoi(b); } fclose(f); } return v == -1 ? -1 : v >= 80 && v <= 200 ? v : 120; }
static void WriteRes(const std::wstring& game, int v) { if (FILE* f = _wfopen((game + L"\\Binaries\\Win32\\lp3vr-resolution.txt").c_str(), L"w")) { if (v < 0) fprintf(f, "auto\n"); else fprintf(f, "%d\n", v); fclose(f); } }
static void ReadHands(const std::wstring& game) { char b[256] = {}; if (FILE* f = _wfopen((game + L"\\Binaries\\Win32\\lp3vr-hands.txt").c_str(), L"r")) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); } _strlwr(b); gWeaponLeft = strstr(b, "weapon=left") != nullptr; gSticksSwap = strstr(b, "sticks=swap") != nullptr; }
static void WriteHands(const std::wstring& game) { std::wstring p = game + L"\\Binaries\\Win32\\lp3vr-hands.txt"; if (!gWeaponLeft && !gSticksSwap) { DeleteFileW(p.c_str()); return; } if (FILE* f = _wfopen(p.c_str(), L"w")) { fprintf(f, "weapon=%s\nsticks=%s\n", gWeaponLeft ? "left" : "right", gSticksSwap ? "swap" : "normal"); fclose(f); } }
static void ShowHands() {
  SetWindowTextW(gHand, gWeaponLeft ? T(L"Waffe: linke Hand", L"Weapon: left hand") : T(L"Waffe: rechte Hand", L"Weapon: right hand"));
  SetWindowTextW(gSticks, gSticksSwap ? T(L"Sticks + Tasten: getauscht", L"Sticks + buttons: swapped") : T(L"Sticks + Tasten: normal", L"Sticks + buttons: normal"));
  InvalidateRect(gHand, nullptr, TRUE); InvalidateRect(gSticks, nullptr, TRUE); }
static void ShowRes(int v) { wchar_t b[64]; if (v < 0) swprintf(b, 64, L"%s", T(L"Auflösung: Auto", L"Resolution: auto")); else swprintf(b, 64, T(L"Auflösung: %d %%", L"Resolution: %d %%"), v); SetWindowTextW(gResText, b); }

static std::wstring Bin(const std::wstring& game) { return game + L"\\Binaries\\Win32\\"; }
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool IsGameDir(const std::wstring& d) { return !d.empty() && Exists(Bin(d) + L"LostPlanetGame.exe"); }

static bool ReadBytes(const std::wstring& p, std::vector<char>& out) {
  HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER n; bool ok = GetFileSizeEx(h, &n) && n.QuadPart < (1LL << 31);
  if (ok) { out.resize((size_t)n.QuadPart); DWORD got = 0; ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, 0) && got == out.size()); }
  CloseHandle(h);
  return ok;
}
static bool GetRes(int id, const void*& data, DWORD& size) {
  HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); if (!r) return false;
  HGLOBAL g = LoadResource(nullptr, r); if (!g) return false;
  data = LockResource(g); size = SizeofResource(nullptr, r);
  return data && size;
}
static std::string Sha256(const void* d, size_t n) {
  BYTE out[32]; std::string s;
  if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)d, (ULONG)n, out, 32) != 0) return s;
  s.assign((char*)out, 32);
  return s;
}
static bool SameAsRes(const std::wstring& path, int id) {
  const void* d; DWORD n; std::vector<char> f;
  if (!GetRes(id, d, n) || !ReadBytes(path, f) || f.size() != n) return false;
  return Sha256(d, n) == Sha256(f.data(), f.size());
}
static bool IsOurLayer(const std::wstring& path) {
  std::vector<char> f; if (!ReadBytes(path, f)) return false;
  size_t m = strlen(kOurMark);
  return std::search(f.begin(), f.end(), kOurMark, kOurMark + m) != f.end();
}
static bool ProcessRunning(const wchar_t* exe) {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (s == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W e{ sizeof e }; bool found = false;
  for (BOOL ok = Process32FirstW(s, &e); ok && !found; ok = Process32NextW(s, &e)) found = !_wcsicmp(e.szExeFile, exe);
  CloseHandle(s);
  return found;
}
static bool GameRunning() { return ProcessRunning(L"LostPlanetGame.exe") || ProcessRunning(L"lp3vr-host.exe"); }

static std::wstring Widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0); if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}
static std::vector<std::string> VdfValues(const std::string& text, const char* key) {
  std::vector<std::string> out; std::string k = std::string("\"") + key + "\"";
  for (size_t p = text.find(k); p != std::string::npos; p = text.find(k, p + 1)) {
    size_t a = text.find('"', p + k.size()); if (a == std::string::npos) break;
    std::string v; size_t i = a + 1;
    for (; i < text.size() && text[i] != '"'; i++) { if (text[i] == '\\' && i + 1 < text.size()) i++; v += text[i]; }
    out.push_back(v);
  }
  return out;
}
static std::wstring FindGame() {
  wchar_t steam[MAX_PATH] = {}; DWORD sz = sizeof steam;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, steam, &sz) != ERROR_SUCCESS) return L"";
  std::vector<std::wstring> libs{ steam };
  std::vector<char> f;
  if (ReadBytes(std::wstring(steam) + L"\\steamapps\\libraryfolders.vdf", f)) for (auto& v : VdfValues(std::string(f.begin(), f.end()), "path")) libs.push_back(Widen(v));
  for (auto& lib : libs) {
    std::vector<char> m;
    if (!ReadBytes(lib + L"\\steamapps\\appmanifest_226720.acf", m)) continue;
    auto dirs = VdfValues(std::string(m.begin(), m.end()), "installdir");
    std::wstring d = lib + L"\\steamapps\\common\\" + (dirs.empty() ? std::wstring(L"Lost Planet 3") : Widen(dirs[0]));
    for (auto& c : d) if (c == L'/') c = L'\\';
    if (IsGameDir(d)) return d;
  }
  return L"";
}

enum State { NoGame, NotInstalled, Installed, OlderVersion };
static State GetState(const std::wstring& game) {
  if (!IsGameDir(game)) return NoGame;
  std::wstring b = Bin(game);
  bool all = true; for (auto& m : kFiles) all = all && SameAsRes(b + m.name, m.res);
  if (all) return Installed;
  return (IsOurLayer(b + L"d3d9.dll") || Exists(b + L"lp3vr-host.exe")) ? OlderVersion : NotInstalled;
}
static bool WriteRes(int id, const std::wstring& to, DWORD& err) {
  const void* d; DWORD n; if (!GetRes(id, d, n)) { err = ERROR_RESOURCE_DATA_NOT_FOUND; return false; }
  std::wstring tmp = to + L".lp3vr-tmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { err = GetLastError(); return false; }
  DWORD put = 0; BOOL ok = WriteFile(h, d, n, &put, 0) && put == n; if (!ok) err = GetLastError();
  CloseHandle(h);
  if (ok && !MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) { err = GetLastError(); ok = FALSE; }
  if (!ok) DeleteFileW(tmp.c_str());
  return ok;
}
static std::wstring ErrText(DWORD e) {
  if (e == ERROR_ACCESS_DENIED) return T(L"Kein Schreibzugriff auf den Spielordner, oder Windows Defender hat eine Datei blockiert. Starte das Programm als Administrator und prüfe den Defender-Verlauf.", L"No write access to the game folder, or Windows Defender blocked a file. Run the installer as administrator and check the Defender history.");
  if (e == ERROR_SHARING_VIOLATION) return T(L"Eine Datei ist gerade in Benutzung. Schließe das Spiel und versuche es noch einmal.", L"A file is in use. Close the game and try again.");
  return std::wstring(T(L"Windows-Fehler ", L"Windows error ")) + std::to_wstring(e) + L".";
}
static bool RemoveMod(const std::wstring& game, std::wstring& msg);
static bool InstallMod(const std::wstring& game, std::wstring& msg) {
  if (!IsGameDir(game)) { msg = T(L"Lost Planet 3 wurde in diesem Ordner nicht gefunden.", L"Lost Planet 3 was not found in this folder."); return false; }
  if (GameRunning()) { msg = T(L"Bitte schließe zuerst das Spiel.", L"Please close the game first."); return false; }
  std::wstring b = Bin(game), d3d = b + L"d3d9.dll", bak = b + kBackup;
  if (Exists(d3d) && !IsOurLayer(d3d) && !Exists(bak) && !CopyFileW(d3d.c_str(), bak.c_str(), TRUE)) { msg = T(L"Eine vorhandene d3d9.dll konnte nicht gesichert werden. ", L"An existing d3d9.dll could not be backed up. ") + ErrText(GetLastError()); return false; }
  for (auto& m : kFiles) {
    DWORD err = 0;
    if (!WriteRes(m.res, b + m.name, err) || !SameAsRes(b + m.name, m.res)) {
      msg = std::wstring(T(L"Die Datei ", L"The file ")) + m.name + T(L" konnte nicht geschrieben werden. ", L" could not be written. ") + ErrText(err ? err : ERROR_ACCESS_DENIED);
      std::wstring ignored; RemoveMod(game, ignored);
      return false;
    }
  }
  msg = T(L"Die VR-Mod ist installiert. Starte die VR-Software deiner Brille (Virtual Desktop, Pimax Play oder SteamVR) und dann das Spiel wie gewohnt über Steam.", L"The VR mod is installed. Start your headset's VR software (Virtual Desktop, Pimax Play or SteamVR), then start the game through Steam as usual.");
  return true;
}
static void RestoreSettingsLeftOver() {
  wchar_t docs[MAX_PATH], la[MAX_PATH];
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs)) || !GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) return;
  std::wstring cfg = std::wstring(docs) + L"\\My Games\\LostPlanetGame\\LostPlanetGame\\Config\\", dat = std::wstring(la) + L"\\LP3VR\\";
  struct { const wchar_t* saved; const wchar_t* ini; } p[] = { { L"systemsettings.original.ini", L"LostPlanetSystemSettings.ini" }, { L"engine.original.ini", L"LostPlanetEngine.ini" } };
  for (auto& x : p) if (Exists(dat + x.saved) && CopyFileW((dat + x.saved).c_str(), (cfg + x.ini).c_str(), FALSE)) DeleteFileW((dat + x.saved).c_str());
}
static bool RemoveMod(const std::wstring& game, std::wstring& msg) {
  if (!IsGameDir(game)) { msg = T(L"Lost Planet 3 wurde in diesem Ordner nicht gefunden.", L"Lost Planet 3 was not found in this folder."); return false; }
  if (GameRunning()) { msg = T(L"Bitte schließe zuerst das Spiel.", L"Please close the game first."); return false; }
  std::wstring b = Bin(game), d3d = b + L"d3d9.dll", bak = b + kBackup;
  bool ours = !Exists(d3d) || IsOurLayer(d3d);
  if (!ours && !Exists(b + L"lp3vr-host.exe")) { msg = T(L"Die VR-Mod ist nicht installiert.", L"The VR mod is not installed."); return false; }
  bool ok = true; DWORD err = 0;
  auto del = [&](const std::wstring& p) { if (Exists(p) && !DeleteFileW(p.c_str())) { err = GetLastError(); ok = false; } };
  if (ours) del(d3d);
  del(b + L"lp3vr-host.exe"); del(b + L"openxr_loader.dll");
  DeleteFileW((b + L"lp3vr-resolution.txt").c_str()); DeleteFileW((b + L"lp3vr-hands.txt").c_str()); DeleteFileW((b + L"lp3vr-texturepool.txt").c_str()); DeleteFileW((b + L"lp3vr-sharpen.txt").c_str());
  if (Exists(bak) && !Exists(d3d)) { if (!MoveFileW(bak.c_str(), d3d.c_str())) { err = GetLastError(); ok = false; } }
  RestoreSettingsLeftOver();
  msg = ok ? std::wstring(T(L"Die VR-Mod ist entfernt. Das Spiel startet wieder normal.", L"The VR mod is removed. The game starts normally again.")) : T(L"Nicht alles konnte entfernt werden. ", L"Not everything could be removed. ") + ErrText(err);
  return ok;
}

static std::vector<std::wstring> ForeignGraphicsFiles(const std::wstring& game) {
  std::vector<std::wstring> found; if (!IsGameDir(game)) return found;
  std::wstring b = Bin(game);
  if (Exists(b + L"d3d9.dll") && !IsOurLayer(b + L"d3d9.dll")) found.push_back(T(L"d3d9.dll (wird gesichert und ist während VR aus)", L"d3d9.dll (backed up, off while VR is installed)"));
  static const wchar_t* const kOther[] = { L"dxgi.dll", L"d3d11.dll", L"d3d10.dll", L"d3d8.dll", L"opengl32.dll", L"dinput8.dll", L"ReShade.ini", L"dxvk.conf", L"d3d9.log", L"enbseries.ini" };
  for (auto n : kOther) if (Exists(b + n)) found.push_back(n);
  if (Exists(b + L"reshade-shaders")) found.push_back(T(L"reshade-shaders (Ordner)", L"reshade-shaders (folder)"));
  return found;
}
static std::wstring ForeignText(const std::vector<std::wstring>& f) {
  std::wstring t = T(L"Im Spielordner liegen Dateien anderer Grafik-Mods (etwa ReShade oder DXVK):\n", L"The game folder contains files of other graphics mods (such as ReShade or DXVK):\n"); for (auto& x : f) t += L"  • " + x + L"\n";
  return t + T(L"\nSie können die VR-Darstellung stören. Am sichersten ist es, sie für VR zu entfernen.", L"\nThey can disturb the VR picture. It is safest to remove them for VR.");
}

static uint32_t Crc32(const char* p, size_t n) {
  static uint32_t t[256]; static bool init = false;
  if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } init = true; }
  uint32_t c = 0xFFFFFFFFu; for (size_t i = 0; i < n; i++) c = t[(c ^ (uint8_t)p[i]) & 0xFF] ^ (c >> 8); return c ^ 0xFFFFFFFFu;
}
static void Put16(std::string& o, uint32_t v) { o += (char)(v & 0xFF); o += (char)((v >> 8) & 0xFF); }
static void Put32(std::string& o, uint32_t v) { Put16(o, v & 0xFFFF); Put16(o, v >> 16); }
static bool WriteZip(const std::wstring& zip, const std::vector<std::pair<std::string, std::vector<char>>>& files) {
  SYSTEMTIME st; GetLocalTime(&st);
  uint32_t dt = ((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay, tm = (st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2);
  std::string out, cen; uint32_t count = 0;
  for (auto& f : files) {
    if (f.second.size() > 0x7FFFFFFF || out.size() > 0x7FFFFFFF) break;
    uint32_t crc = Crc32(f.second.data(), f.second.size()), n = (uint32_t)f.second.size(), off = (uint32_t)out.size();
    Put32(out, 0x04034b50); Put16(out, 10); Put16(out, 0); Put16(out, 0); Put16(out, tm); Put16(out, dt); Put32(out, crc); Put32(out, n); Put32(out, n); Put16(out, (uint32_t)f.first.size()); Put16(out, 0);
    out += f.first; out.append(f.second.data(), f.second.size());
    Put32(cen, 0x02014b50); Put16(cen, 20); Put16(cen, 10); Put16(cen, 0); Put16(cen, 0); Put16(cen, tm); Put16(cen, dt); Put32(cen, crc); Put32(cen, n); Put32(cen, n);
    Put16(cen, (uint32_t)f.first.size()); Put16(cen, 0); Put16(cen, 0); Put16(cen, 0); Put16(cen, 0); Put32(cen, 0); Put32(cen, off); cen += f.first; count++;
  }
  uint32_t cenOff = (uint32_t)out.size(); out += cen;
  Put32(out, 0x06054b50); Put16(out, 0); Put16(out, 0); Put16(out, count); Put16(out, count); Put32(out, (uint32_t)cen.size()); Put32(out, cenOff); Put16(out, 0);
  HANDLE h = CreateFileW(zip.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0); if (h == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0; BOOL ok = WriteFile(h, out.data(), (DWORD)out.size(), &put, 0) && put == out.size(); CloseHandle(h);
  if (!ok) DeleteFileW(zip.c_str()); return ok != FALSE;
}
static bool CollectLogs(std::wstring& zipOut, std::wstring& msg) {
  wchar_t la[MAX_PATH], desk[MAX_PATH];
  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH) || FAILED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) { msg = T(L"Der Ordner für die Protokolle wurde nicht gefunden.", L"The log folder was not found."); return false; }
  std::wstring dir = std::wstring(la) + L"\\LP3VR\\";
  std::vector<std::pair<std::string, std::vector<char>>> files;
  auto add = [&](const std::wstring& name) { std::vector<char> d; if (!ReadBytes(dir + name, d)) return; std::string a; for (wchar_t c : name) a += (c < 128 ? (char)c : '_'); files.push_back({ a, std::move(d) }); };
  static const wchar_t* const kPatterns[] = { L"*.log", L"*.dmp", L"*.txt" };
  for (auto pat : kPatterns) { WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((dir + pat).c_str(), &fd); if (f == INVALID_HANDLE_VALUE) continue;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.nFileSizeHigh == 0 && fd.nFileSizeLow < 200u * 1024 * 1024) add(fd.cFileName); } while (FindNextFileW(f, &fd)); FindClose(f); }
  { std::string info = "installer=0.9.6.1\r\ngame=" ; { std::wstring g = gGame; size_t u = g.find(L"\\Users\\"); if (u == std::wstring::npos) u = g.find(L"\\users\\"); if (u != std::wstring::npos) { size_t s = u + 7, e = g.find(L'\\', s); g.replace(s, (e == std::wstring::npos ? g.size() : e) - s, L"<user>"); }
    for (wchar_t c : g) info += (c < 128 ? (char)c : '_'); }
    info += "\r\nstate=" + std::to_string((int)GetState(gGame)) + "\r\n";
    for (auto& x : ForeignGraphicsFiles(gGame)) { info += "foreign="; for (wchar_t c : x) info += (c < 128 ? (char)c : '_'); info += "\r\n"; }
    files.push_back({ "installer-info.txt", std::vector<char>(info.begin(), info.end()) }); }
  if (files.size() <= 1) { msg = T(L"Es gibt noch keine Protokolle. Starte das Spiel einmal mit der Mod, dann noch einmal versuchen.", L"There are no logs yet. Start the game once with the mod, then try again."); return false; }
  SYSTEMTIME st; GetLocalTime(&st); wchar_t name[96]; swprintf(name, 96, T(L"\\LP3VR-Protokolle-%04d%02d%02d-%02d%02d.zip", L"\\LP3VR-Logs-%04d%02d%02d-%02d%02d.zip"), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
  zipOut = std::wstring(desk) + name;
  if (!WriteZip(zipOut, files)) { msg = T(L"Die Zip-Datei konnte nicht auf den Desktop geschrieben werden.", L"The zip file could not be written to the desktop."); return false; }
  msg = T(L"Die Protokolle liegen jetzt auf dem Desktop:\n", L"The logs are now on your desktop:\n") + zipOut.substr(zipOut.find_last_of(L'\\') + 1) + T(L"\n\nDiese Datei bitte mit der Fehlerbeschreibung schicken.", L"\n\nPlease send this file together with a description of the problem.");
  return true;
}

static Gdiplus::Bitmap* gScheme; static HWND gSchemeWnd;
static Gdiplus::Bitmap* LoadScheme() {
  HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(gEn ? 105 : 104), (LPCWSTR)RT_RCDATA); if (!r) return nullptr;
  DWORD n = SizeofResource(nullptr, r); const void* d = LockResource(LoadResource(nullptr, r)); if (!d || !n) return nullptr;
  HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, n); if (!hg) return nullptr; memcpy(GlobalLock(hg), d, n); GlobalUnlock(hg);
  IStream* s = nullptr; if (FAILED(CreateStreamOnHGlobal(hg, TRUE, &s))) { GlobalFree(hg); return nullptr; }
  Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromStream(s); s->Release();
  if (b && b->GetLastStatus() != Gdiplus::Ok) { delete b; b = nullptr; }
  return b;
}
static LRESULT CALLBACK SchemeProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_PAINT) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; GetClientRect(h, &rc);
    if (gScheme) { Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
      g.DrawImage(gScheme, Gdiplus::Rect(0, 0, rc.right, rc.bottom)); }
    EndPaint(h, &ps); return 0;
  }
  if (m == WM_ERASEBKGND) return 1;
  if (m == WM_SIZE) { InvalidateRect(h, nullptr, FALSE); return 0; }
  if (m == WM_KEYDOWN && w == VK_ESCAPE) { DestroyWindow(h); return 0; }
  if (m == WM_DESTROY) { gSchemeWnd = nullptr; return 0; }
  return DefWindowProcW(h, m, w, l);
}
static void ShowScheme() {
  if (gSchemeWnd) { SetForegroundWindow(gSchemeWnd); return; }
  if (!gScheme) gScheme = LoadScheme();
  if (!gScheme) { MessageBoxW(gWnd, T(L"Das Bild mit der Steuerung konnte nicht geladen werden.", L"The controls picture could not be loaded."), L"Lost Planet 3 VR", MB_ICONERROR); return; }
  static bool reg; if (!reg) { reg = true; WNDCLASSW wc{}; wc.lpfnWndProc = SchemeProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"LP3VRScheme"; wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW); RegisterClassW(&wc); }
  RECT work; SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  double iw = gScheme->GetWidth(), ih = gScheme->GetHeight(), aw = (work.right - work.left) * 0.9, ah = (work.bottom - work.top) * 0.9;
  double k = aw / iw < ah / ih ? aw / iw : ah / ih; if (k > 1.0) k = 1.0;
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX;
  RECT rc{ 0, 0, (LONG)(iw * k), (LONG)(ih * k) }; AdjustWindowRect(&rc, style, FALSE);
  int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
  gSchemeWnd = CreateWindowW(L"LP3VRScheme", T(L"Lost Planet 3 VR \u2013 Steuerung", L"Lost Planet 3 VR \u2013 Controls"), style, work.left + ((work.right - work.left) - ww) / 2, work.top + ((work.bottom - work.top) - wh) / 2, ww, wh, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  ShowWindow(gSchemeWnd, SW_SHOW);
}

static HBITMAP gBg; static HBRUSH gEditBrush; static HFONT gBtnFont;
static void DrawButton(const DRAWITEMSTRUCT* di) {
  HDC dc = di->hDC; RECT r = di->rcItem; int w = r.right - r.left, h = r.bottom - r.top;
  HDC mem = CreateCompatibleDC(dc); HBITMAP buf = CreateCompatibleBitmap(dc, w, h); HGDIOBJ oldB = SelectObject(mem, buf);
  { RECT pr; GetWindowRect(di->hwndItem, &pr); MapWindowPoints(nullptr, GetParent(di->hwndItem), (POINT*)&pr, 2);
    HDC bg = CreateCompatibleDC(dc); HGDIOBJ ob = SelectObject(bg, gBg); BitBlt(mem, 0, 0, w, h, bg, pr.left, pr.top, SRCCOPY); SelectObject(bg, ob); DeleteDC(bg); }
  bool dis = di->itemState & ODS_DISABLED, down = (di->itemState & ODS_SELECTED) || (di->hwndItem == gAuto && gResAuto) || (di->hwndItem == gHand && gWeaponLeft) || (di->hwndItem == gSticks && gSticksSwap), focus = di->itemState & ODS_FOCUS;
  { Gdiplus::Graphics g(mem); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath p; float rr = h * 0.22f, x0 = 0.5f, y0 = 0.5f, x1 = w - 1.5f, y1 = h - 1.5f;
    p.AddArc(x0, y0, rr * 2, rr * 2, 180, 90); p.AddArc(x1 - rr * 2, y0, rr * 2, rr * 2, 270, 90); p.AddArc(x1 - rr * 2, y1 - rr * 2, rr * 2, rr * 2, 0, 90); p.AddArc(x0, y1 - rr * 2, rr * 2, rr * 2, 90, 90); p.CloseFigure();
    Gdiplus::SolidBrush fill(dis ? Gdiplus::Color(150, 20, 28, 34) : down ? Gdiplus::Color(225, 22, 92, 104) : Gdiplus::Color(185, 10, 34, 44)); g.FillPath(&fill, &p);
    Gdiplus::Pen edge(dis ? Gdiplus::Color(120, 90, 110, 120) : (focus || down) ? Gdiplus::Color(255, 70, 220, 235) : Gdiplus::Color(200, 47, 170, 185), focus ? 1.6f : 1.1f); g.DrawPath(&edge, &p); }
  wchar_t txt[64]; GetWindowTextW(di->hwndItem, txt, 64);
  SetBkMode(mem, TRANSPARENT); SetTextColor(mem, dis ? RGB(110, 125, 132) : RGB(232, 244, 248)); HGDIOBJ of = SelectObject(mem, gBtnFont);
  RECT tr{ 0, 0, w, h }; DrawTextW(mem, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE); SelectObject(mem, of);
  BitBlt(dc, r.left, r.top, w, h, mem, 0, 0, SRCCOPY); SelectObject(mem, oldB); DeleteObject(buf); DeleteDC(mem);
}
static std::wstring SteamArt() {
  wchar_t steam[MAX_PATH] = {}; DWORD sz = sizeof steam;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, steam, &sz) != ERROR_SUCCESS) return L"";
  std::wstring c = std::wstring(steam) + L"\\appcache\\librarycache\\";
  const wchar_t* tries[] = { L"226720\\library_hero.jpg", L"226720_library_hero.jpg", L"226720\\header.jpg", L"226720_header.jpg" };
  for (auto t : tries) { std::wstring p = c + t; for (auto& ch : p) if (ch == L'/') ch = L'\\'; if (Exists(p)) return p; }
  return L"";
}
static void MakeBackground(int w, int h) {
  std::wstring p = SteamArt(); if (p.empty()) return;
  Gdiplus::Bitmap img(p.c_str()); if (img.GetLastStatus() != Gdiplus::Ok || !img.GetWidth() || !img.GetHeight()) return;
  Gdiplus::Bitmap out(w, h, PixelFormat32bppARGB); Gdiplus::Graphics g(&out);
  g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
  double iw = img.GetWidth(), ih = img.GetHeight(), k = (double)w / iw > (double)h / ih ? (double)w / iw : (double)h / ih;
  int dw = (int)(iw * k + 0.5), dh = (int)(ih * k + 0.5);
  g.DrawImage(&img, Gdiplus::Rect((w - dw) / 2, (h - dh) / 2, dw, dh));
  Gdiplus::LinearGradientBrush shade(Gdiplus::Point(0, 0), Gdiplus::Point(0, h), Gdiplus::Color(120, 0, 8, 16), Gdiplus::Color(215, 0, 8, 16));
  g.FillRectangle(&shade, 0, 0, w, h);
  out.GetHBITMAP(Gdiplus::Color(0, 0, 0), &gBg);
}
static void Refresh() {
  State s = GetState(gGame);
  const wchar_t* t = L"";
  switch (s) {
    case NoGame: t = T(L"Lost Planet 3 wurde nicht gefunden. Wähle den Spielordner über „Ordner wählen“ aus.", L"Lost Planet 3 was not found. Choose the game folder with \u201cChoose folder\u201d."); break;
    case NotInstalled: t = T(L"Status: nicht installiert. Das Spiel startet normal am Monitor.", L"Status: not installed. The game starts normally on the monitor."); break;
    case Installed: t = T(L"Status: installiert. Das Spiel startet automatisch in VR.", L"Status: installed. The game starts in VR automatically."); break;
    case OlderVersion: t = T(L"Status: eine andere Version der Mod ist installiert. „Installieren“ ersetzt sie.", L"Status: another version of the mod is installed. \u201cInstall\u201d replaces it."); break;
  }
  std::wstring st = t; if (s != NoGame && !ForeignGraphicsFiles(gGame).empty()) st += T(L" Achtung: Dateien anderer Grafik-Mods im Spielordner.", L" Note: files of other graphics mods in the game folder.");
  SetWindowTextW(gStatus, st.c_str());
  SetWindowTextW(gPath, gGame.c_str());
  EnableWindow(gInstall, s == NotInstalled || s == OlderVersion);
  EnableWindow(gRemove, s == Installed || s == OlderVersion);
  EnableWindow(gStart, s != NoGame);
  { int v = ReadRes(gGame); gResAuto = v < 0; EnableWindow(gRes, s != NoGame && !gResAuto); EnableWindow(gAuto, s != NoGame); if (!gResAuto) SendMessageW(gRes, TBM_SETPOS, TRUE, std::clamp(v, 100, 200)); ShowRes(v); InvalidateRect(gAuto, nullptr, TRUE); }
  ReadHands(gGame); EnableWindow(gHand, s != NoGame); EnableWindow(gSticks, s != NoGame); ShowHands();
  if (gBg) RedrawWindow(gWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
static void Browse() {
  wchar_t name[MAX_PATH]; BROWSEINFOW bi{}; bi.hwndOwner = gWnd; bi.pszDisplayName = name;
  bi.lpszTitle = T(L"Ordner von Lost Planet 3 wählen", L"Choose the Lost Planet 3 folder"); bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
  PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi); if (!id) return;
  wchar_t path[MAX_PATH * 2]; bool got = SHGetPathFromIDListW(id, path); CoTaskMemFree(id);
  if (!got) return;
  if (IsGameDir(path)) { gGame = path; Refresh(); }
  else MessageBoxW(gWnd, T(L"In diesem Ordner liegt Lost Planet 3 nicht. Gesucht wird Binaries\\Win32\\LostPlanetGame.exe.", L"Lost Planet 3 is not in this folder. Looking for Binaries\\Win32\\LostPlanetGame.exe."), L"Lost Planet 3 VR", MB_ICONWARNING);
}
enum { ID_INSTALL = 1, ID_REMOVE, ID_START, ID_BROWSE, ID_CLOSE, ID_SCHEME, ID_LOGS, ID_LANG, ID_AUTO, ID_HAND, ID_STICKS };
static void ApplyLang() {
  SetWindowTextW(gBrowse, T(L"Ordner wählen", L"Choose folder"));
  SetWindowTextW(gInstall, T(L"Installieren", L"Install"));
  SetWindowTextW(gRemove, T(L"Entfernen", L"Remove"));
  SetWindowTextW(gStart, T(L"Spiel starten", L"Start game"));
  SetWindowTextW(gClose, T(L"Schließen", L"Close"));
  SetWindowTextW(gNote, T(L"Vor jedem Start die VR-Software der Brille starten. Spielstände und das Spiel selbst werden nicht verändert. Für Multiplayer die Mod vorher entfernen.", L"Start your headset's VR software before each start. Saves and the game itself are not changed. Remove the mod before playing multiplayer."));
  SetWindowTextW(gScheme2, T(L"Steuerung anzeigen", L"Show controls"));
  SetWindowTextW(gLogs, T(L"Protokolle sammeln", L"Collect logs"));
  SetWindowTextW(gLang, gEn ? L"Deutsch" : L"English");
  Refresh();
}
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_COMMAND) {
    std::wstring msg;
    switch (LOWORD(w)) {
      case ID_INSTALL: { auto foreign = ForeignGraphicsFiles(gGame); if (!foreign.empty() && MessageBoxW(h, (ForeignText(foreign) + T(L"\n\nTrotzdem installieren?", L"\n\nInstall anyway?")).c_str(), L"Lost Planet 3 VR", MB_ICONWARNING | MB_YESNO) != IDYES) break;
        bool ok = InstallMod(gGame, msg); Refresh(); MessageBoxW(h, msg.c_str(), L"Lost Planet 3 VR", ok ? MB_ICONINFORMATION : MB_ICONERROR); break; }
      case ID_REMOVE: { bool ok = RemoveMod(gGame, msg); Refresh(); MessageBoxW(h, msg.c_str(), L"Lost Planet 3 VR", ok ? MB_ICONINFORMATION : MB_ICONERROR); break; }
      case ID_START: ShellExecuteW(h, L"open", L"steam://rungameid/226720", nullptr, nullptr, SW_SHOWNORMAL); break;
      case ID_BROWSE: Browse(); break;
      case ID_SCHEME: ShowScheme(); break;
      case ID_LOGS: { std::wstring zip; bool ok = CollectLogs(zip, msg); MessageBoxW(h, msg.c_str(), L"Lost Planet 3 VR", ok ? MB_ICONINFORMATION : MB_ICONWARNING);
        if (ok) { std::wstring arg = L"/select,\"" + zip + L"\""; ShellExecuteW(h, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL); } break; }
      case ID_CLOSE: DestroyWindow(h); break;
      case ID_AUTO: gResAuto = !gResAuto; WriteRes(gGame, gResAuto ? -1 : (int)SendMessageW(gRes, TBM_GETPOS, 0, 0)); Refresh(); break;
      case ID_HAND: gWeaponLeft = !gWeaponLeft; WriteHands(gGame); Refresh(); break;
      case ID_STICKS: gSticksSwap = !gSticksSwap; WriteHands(gGame); Refresh(); break;
      case ID_LANG: gEn = !gEn; SaveLang(); if (gSchemeWnd) DestroyWindow(gSchemeWnd); delete gScheme; gScheme = nullptr; ApplyLang(); break;
    }
    return 0;
  }
  if (m == WM_HSCROLL && (HWND)l == gRes) {
    int v = (int)SendMessageW(gRes, TBM_GETPOS, 0, 0), s = (v + 2) / 5 * 5; if (s != v) SendMessageW(gRes, TBM_SETPOS, TRUE, s);
    ShowRes(s); if (gBg) { RECT r; GetWindowRect(gResText, &r); MapWindowPoints(nullptr, h, (POINT*)&r, 2); RedrawWindow(h, &r, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW); }
    if (LOWORD(w) == SB_ENDSCROLL || LOWORD(w) == TB_ENDTRACK) WriteRes(gGame, s);
    return 0; }
  if (m == WM_ERASEBKGND && gBg) { HDC dc = (HDC)w, mem = CreateCompatibleDC(dc); HGDIOBJ old = SelectObject(mem, gBg); RECT rc; GetClientRect(h, &rc); BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY); SelectObject(mem, old); DeleteDC(mem); return 1; }
  if (m == WM_DRAWITEM && gBg) { DrawButton((const DRAWITEMSTRUCT*)l); return TRUE; }
  if (m == WM_CTLCOLORSTATIC) {
    if ((HWND)l == gPath) { if (gBg) { SetTextColor((HDC)w, RGB(225, 238, 243)); SetBkColor((HDC)w, RGB(12, 30, 38)); } else { SetTextColor((HDC)w, RGB(20, 20, 20)); SetBkColor((HDC)w, RGB(255, 255, 255)); } return (LRESULT)gEditBrush; }
    if ((HWND)l == gRes && gResBrush) { RECT r; GetWindowRect(gRes, &r); MapWindowPoints(nullptr, h, (POINT*)&r, 2); SetBrushOrgEx((HDC)w, -r.left, -r.top, nullptr); return (LRESULT)gResBrush; }
    SetBkMode((HDC)w, TRANSPARENT);
    if (gBg) { SetTextColor((HDC)w, RGB(235, 245, 250)); return (LRESULT)GetStockObject(NULL_BRUSH); }
    return (LRESULT)GetSysColorBrush(COLOR_WINDOW); }
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int show) {
  gGame = FindGame();
  LoadLang();
  { int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc); cmd = (argv && argc > 1) ? argv[1] : nullptr; }
  if (cmd && *cmd) {
    std::wstring msg;
    if (!_wcsicmp(cmd, L"/status")) { State s = GetState(gGame); return s == Installed ? 0 : s == NotInstalled ? 1 : s == OlderVersion ? 2 : 3; }
    if (!_wcsicmp(cmd, L"/install")) return InstallMod(gGame, msg) ? 0 : 4;
    if (!_wcsicmp(cmd, L"/uninstall")) return RemoveMod(gGame, msg) ? 0 : 4;
    return 5;
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  ULONG_PTR gdipToken = 0; Gdiplus::GdiplusStartupInput gsi; Gdiplus::GdiplusStartup(&gdipToken, &gsi, nullptr);
  INITCOMMONCONTROLSEX ic{ sizeof ic, ICC_STANDARD_CLASSES | ICC_BAR_CLASSES }; InitCommonControlsEx(&ic);
  WNDCLASSW wc{}; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"LP3VRInstaller"; wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW); wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
  RegisterClassW(&wc);
  int dpi = GetDpiForSystem(); auto S = [dpi](int v) { return MulDiv(v, dpi, 96); };
  MakeBackground(S(560), S(384)); if (gBg) gResBrush = CreatePatternBrush(gBg); gEditBrush = CreateSolidBrush(gBg ? RGB(12, 30, 38) : RGB(255, 255, 255));
  RECT rc{ 0, 0, S(560), S(384) }; DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; AdjustWindowRect(&rc, style, FALSE);
  gWnd = CreateWindowW(wc.lpszClassName, L"Lost Planet 3 VR", style, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
  HFONT font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  gBtnFont = font;
  HFONT bold = CreateFontW(-S(20), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  auto Make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int x, int y, int w, int h, int id, HFONT f) {
    if (gBg && !wcscmp(cls, L"BUTTON")) st = (st & ~(DWORD)0xF) | BS_OWNERDRAW;
    if (gBg && !wcscmp(cls, L"EDIT")) st &= ~(DWORD)WS_BORDER;
    HWND c = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(w), S(h), gWnd, (HMENU)(INT_PTR)id, inst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE); return c; };
  Make(L"STATIC", L"Lost Planet 3 VR", 0, 20, 16, 400, 28, 0, bold);
  gLang = Make(L"BUTTON", L"", WS_TABSTOP, 440, 14, 100, 28, ID_LANG, font);
  gStatus = Make(L"STATIC", L"", 0, 20, 50, 520, 42, 0, font);
  gPath = Make(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, 20, 98, 400, 26, 0, font);
  gBrowse = Make(L"BUTTON", L"", WS_TABSTOP, 428, 97, 112, 28, ID_BROWSE, font);
  gInstall = Make(L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, 20, 140, 124, 34, ID_INSTALL, font);
  gRemove = Make(L"BUTTON", L"", WS_TABSTOP, 152, 140, 124, 34, ID_REMOVE, font);
  gStart = Make(L"BUTTON", L"", WS_TABSTOP, 284, 140, 124, 34, ID_START, font);
  gClose = Make(L"BUTTON", L"", WS_TABSTOP, 416, 140, 124, 34, ID_CLOSE, font);
  gNote = Make(L"STATIC", L"", 0, 20, 190, 520, 44, 0, font);
  gScheme2 = Make(L"BUTTON", L"", WS_TABSTOP, 20, 244, 180, 34, ID_SCHEME, font);
  gLogs = Make(L"BUTTON", L"", WS_TABSTOP, 208, 244, 180, 34, ID_LOGS, font);
  gResText = Make(L"STATIC", L"", 0, 20, 296, 150, 26, 0, font);
  gRes = Make(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_AUTOTICKS | TBS_BOTTOM, 170, 292, 284, 32, 0, font);
  gAuto = Make(L"BUTTON", L"Auto", WS_TABSTOP, 462, 292, 78, 30, ID_AUTO, font);
  gHand = Make(L"BUTTON", L"", WS_TABSTOP, 20, 338, 256, 30, ID_HAND, font);
  gSticks = Make(L"BUTTON", L"", WS_TABSTOP, 284, 338, 256, 30, ID_STICKS, font);
  SendMessageW(gRes, TBM_SETRANGE, TRUE, MAKELPARAM(100, 200)); SendMessageW(gRes, TBM_SETTICFREQ, 10, 0); SendMessageW(gRes, TBM_SETLINESIZE, 0, 5); SendMessageW(gRes, TBM_SETPAGESIZE, 0, 5);
  ApplyLang();
  ShowWindow(gWnd, show);
  MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { if (!IsDialogMessageW(gWnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
  return 0;
}

