// Lost Planet 3 VR - game-side logic: camera, view modes, aiming, HUD placement.
#include <algorithm>

static uint8_t* gFnClass;
static uint8_t* FindByPath(const char* cls, const char* path) {
  for (int i = 0; i < gObjects->num; i++) {
    uint8_t* o = Obj(i); if (!o) continue;
    uint8_t* c = ObjClass(o); if (!c || strcmp(ObjName(c), cls)) continue;
    if (ObjPath(o) == path) return o;
  }
  return nullptr;
}
static int PropOff(const char* cls, const char* path) {
  uint8_t* p = FindByPath(cls, path); int off = -1;
  if (p) Rd(p + oPropOff, off);
  Log("prop %s = %s0x%x", path, p ? "" : "MISSING ", off);
  return off;
}

struct Fns {
  uint8_t* ticks[8]; int tickN; uint8_t* takeDmg, *ftTouch, *ftUnTouch, *hideCross, *boneNames, *boneParent, *hideBone, *unhideBone, *showCursor, *hideRet, *hideRetCover, *showCluster, *trace2, *console, *setHidden, *socket, *view, *fovPC, *fovCam, *aim, *aimInv, *fireLoc, *trace, *traceSP, *firstPerson, *setAbs, *setTrans, *setRot, *setNoSee, *forceUpd;
  uint8_t* post[16]; int postN;
} F;
static int oSkelAsset = -1, oStatAsset = -1, oVT = -1, oAll = -1, oMuzSock = -1, oPawn = -1, oLoc = -1, oEye = -1, oWI = -1, oPauser = -1, oCin = -1, oCam = -1, oWeap = -1, oWMesh = -1, oMesh = -1;
static uint32_t cinMask = 1;
static volatile bool gGameReady;

static const float kUU = 100.f;
struct V3 { float x, y, z; };
struct Rot { int p, y, r; };
static V3 QRotV(const VrPose& q, V3 v) {
  V3 t{ 2 * (q.qy * v.z - q.qz * v.y), 2 * (q.qz * v.x - q.qx * v.z), 2 * (q.qx * v.y - q.qy * v.x) };
  return { v.x + q.qw * t.x + (q.qy * t.z - q.qz * t.y), v.y + q.qw * t.y + (q.qz * t.x - q.qx * t.z), v.z + q.qw * t.z + (q.qx * t.y - q.qy * t.x) };
}
static V3 ToUE(V3 v) { return { -v.z, v.x, v.y }; }
static V3 YawBy(V3 v, float yawRad) { float c = cosf(yawRad), s = sinf(yawRad); return { v.x * c - v.y * s, v.x * s + v.y * c, v.z }; }
static float Y2R(int y) { return y * (6.2831853f / 65536.f); }
static int R2U(float r) { return (int)(r * (65536.f / 6.2831853f)); }
static Rot PoseRot(const VrPose& p, int baseYaw) {
  float by = Y2R(baseYaw);
  V3 f = YawBy(ToUE(QRotV(p, { 0, 0, -1 })), by), r = YawBy(ToUE(QRotV(p, { 1, 0, 0 })), by), u = YawBy(ToUE(QRotV(p, { 0, 1, 0 })), by);
  Rot o;
  o.y = R2U(atan2f(f.y, f.x));
  o.p = R2U(atan2f(f.z, sqrtf(f.x * f.x + f.y * f.y)));
  o.r = R2U(atan2f(-r.z, u.z));
  return o;
}
static V3 PoseOffset(const VrPose& p, int baseYaw) {
  V3 v = YawBy(ToUE({ p.px, p.py, p.pz }), Y2R(baseYaw));
  return { v.x * kUU, v.y * kUU, v.z * kUU };
}
static float EyeNarrow() { static float k = -1.f; if (k < 0.f) { k = 0.2f; bool got = false; if (FILE* f = _wfopen(InData(L"eye-distance.txt").c_str(), L"r")) { char ln[32] = {}; got = true; if (fgets(ln, sizeof ln, f)) { int p = atoi(ln); if (p >= 20 && p <= 100) k = 1.f - p / 100.f;   } fclose(f); } Log("eye distance %d percent (file %s)", (int)((1.f - k) * 100.f + 0.5f), got ? "read" : "none"); } return k; }
static bool ReadPoseBlock(VrPose& eye, uint32_t e, VrPose& raw, VrFov& fov, VrPose& aim, VrPose& grip, uint32_t& valid) {
  if (!S) return false;
  for (int i = 0; i < 4; i++) {
    uint32_t a = S->poseSeq; MemoryBarrier();
    if (a & 1) { YieldProcessor(); continue; }
    eye = S->viewRel[e]; raw = S->view[e]; { float b = S->monoBlend; if (EyeNarrow() > b) b = EyeNarrow(); if (b > 0.f) { VrPose hr = S->headRel, h = S->head; eye.px += (hr.px - eye.px) * b; eye.py += (hr.py - eye.py) * b; eye.pz += (hr.pz - eye.pz) * b; raw.px += (h.px - raw.px) * b; raw.py += (h.py - raw.py) * b; raw.pz += (h.pz - raw.pz) * b; } } fov = S->fov[e]; aim = S->aimRel[1]; grip = S->gripRel[1]; valid = S->ctrlValid[1];
    MemoryBarrier();
    if (S->poseSeq == a) return true;
  }
  return false;
}
static double gModPI, gModPE, gModView, gModPost, gModLaser, gModHud, gModBody, gModWeapon, gModSnow, gModCursor, gModLamp; static uint32_t gModPICalls;
struct ModClock { double& acc; double t; ModClock(double& a) : acc(a), t(Now()) {} ~ModClock() { acc += Now() - t; } };
static bool HostLive() { return S && S->hostPid && S->sessionState >= 3 && S->sessionState <= 5; }

typedef void(__fastcall* PEFn)(void*, void*, void*, void*, void*);
static PEFn oPE;
static bool Alive(void* obj) { int idx = -1; return obj && Rd((uint8_t*)obj + oIndex, idx) && idx >= 0 && idx < gObjects->num && Obj(idx) == (uint8_t*)obj; }
static void CallFn(void* obj, uint8_t* fn, void* parms) {
  if (!oPE || !obj || !fn) return;
  if (!Alive(obj)) { static int lg; if (lg++ < 10) Log("call to %s skipped: the object is gone", ObjName(fn)); return; }
  oPE(obj, nullptr, fn, parms, nullptr);
}

struct FrameTag { uint32_t eye, stereo; VrPose pose; VrFov src; int yaw; uint32_t serial, noview, step; };
static uint32_t gStepCur, gStepId;
typedef void(__fastcall* VpDrawFn)(void* self, void* edx, int present);
static VpDrawFn oVpDraw; static int gPassEnds; static bool gTwoEyesHook; static volatile bool gPairFirst, gPairActive; static uint32_t gPairs;
static void PaceToHeadset(); static void PairDiag(int pass); static void DynRes();
static void __fastcall HkVpDraw(void* self, void* edx, int present) {
  if (!S || !S->syncEyes || S->mode != MODE_STEREO) { gPairActive = false; oVpDraw(self, edx, present); return; }
  gPairActive = true; PaceToHeadset();
  if (!++gStepId) gStepId = 1; gStepCur = gStepId; gPairs++; S->pairBegun = gStepId;
  PairDiag(0); gPassEnds = 0; gPairFirst = true; oVpDraw(self, edx, present);
  PairDiag(1); gPassEnds = 0; gPairFirst = false; oVpDraw(self, edx, present);
  PairDiag(2);
  DynRes();
  gStepCur = 0;
}
static void InstallTwoEyes() {
  uint8_t* f = gModBase + 0x530a50; uint8_t b[20] = {}; static const uint8_t want[] = { 0x6a, 0xff, 0x68 }; static const uint8_t want2[] = { 0x64, 0xa1, 0, 0, 0, 0, 0x50, 0x81, 0xec, 0x24, 0x01, 0, 0 };
  if (!Rd(f, b) || memcmp(b, want, 3) || memcmp(b + 7, want2, sizeof want2)) { Log("both eyes per step: the viewport draw function is not where expected (another game version?), not used"); return; }
  if (MH_CreateHook(f, (void*)HkVpDraw, (void**)&oVpDraw) != MH_OK || MH_EnableHook(f) != MH_OK) { Log("both eyes per step: hook failed"); return; }
  gTwoEyesHook = true; Log("both eyes per step: viewport draw hooked at +0x530a50 (on and off with L3+A in 3D, remembered)");
}
static LONGLONG gLastPushQpc; static uint32_t gNoViewTags;
static uint32_t gPushSerial; static volatile uint32_t gLastTagSerial, gLastTagEye; static volatile bool gLastTagStereo;
static const uint32_t kQ = 16;
static FrameTag gQ[kQ];
static volatile LONG gQHead, gQTail;
static bool gViewSincePush;
static uint32_t gCurEye;
static DWORD gAaAt; static int gAaLeft; static int oBlurAmt = -1, oAoQuality = -1; struct PpFx { uint8_t* o; int idx; }; static std::vector<PpFx> gPpFx; static int gPpCursor = -1;
static FrameTag gCur;
static bool gViewDone;
static volatile bool gForceScreen;
static volatile float gTurnScale = 0.9f;
static volatile int gSnapDeg = 30; static volatile float gSnapBoost = 4.f; static uint8_t* gCamRotInFn; static uint8_t* gPlayerInputFn; static int oATurn = -1, oPCam = -1, oCamType = -1, oCamMode = -1, oRotFromInput = -1; static bool gSnapDirectFailed = true; static volatile bool gSnapActive, gSnapPulse; static volatile DWORD gSnapPulseUntil; static volatile float gSnapPulseDir;
static volatile int gOptView;
static uint8_t *gOptTopFn, *gOptCtrlTopFn, *gOptClosedFn, *gOptCtrlClosedFn; static std::vector<uint8_t*> gTopViewFns;
static void SnapFile(wchar_t* p, int n) { wchar_t b[MAX_PATH] = {}; GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); _snwprintf(p, n, L"%ls\\LP3VR\\snap-turn.txt", b); }
static void SnapLoad() { wchar_t p[MAX_PATH]; SnapFile(p, MAX_PATH); FILE* fp = _wfopen(p, L"r"); if (fp) { int v = -1; if (fscanf(fp, "%d", &v) == 1 && (v == 0 || v == 30 || v == 45)) gSnapDeg = v; fclose(fp); } Log("snap turn: %d degrees (0 = smooth)", (int)gSnapDeg); }
static void SnapSave() { wchar_t p[MAX_PATH]; SnapFile(p, MAX_PATH); FILE* fp = _wfopen(p, L"w"); if (fp) { fprintf(fp, "%d\n", (int)gSnapDeg); fclose(fp); } }
static volatile int gRefreshHz = 0;
static void RefreshFile(wchar_t* p, int n) { wchar_t b[MAX_PATH] = {}; GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); _snwprintf(p, n, L"%ls\\LP3VR\\refresh-rate.txt", b); }
static void RefreshLoad() { wchar_t p[MAX_PATH]; RefreshFile(p, MAX_PATH); FILE* fp = _wfopen(p, L"r"); if (fp) { int v = 0; if (fscanf(fp, "%d", &v) == 1 && v >= 0 && v <= 240) gRefreshHz = v; fclose(fp); } if (S) S->refreshWant = (uint32_t)gRefreshHz; Log("refresh rate: %d Hz (0 = headset software)", (int)gRefreshHz); }
static void RefreshSave() { wchar_t p[MAX_PATH]; RefreshFile(p, MAX_PATH); FILE* fp = _wfopen(p, L"w"); if (fp) { fprintf(fp, "%d\n", (int)gRefreshHz); fclose(fp); } }
static int NextRefresh() {
  if (!S || !S->refreshCount) return 0;
  int best = 0; for (uint32_t i = 0; i < S->refreshCount && i < 8; i++) { int r = (int)(S->refreshRates[i] + 0.5f); if (r > gRefreshHz && (!best || r < best)) best = r; }
  return best;
}
static volatile uint32_t gWantMode = MODE_SCREEN; static DWORD gLevelStartAt; static bool gLoadPauseArmed, gLoadPauseSeen;
static volatile bool gFastTravelZone;
static volatile float gRigPitchErr, gRigHeadPitch; static volatile bool gRigPitchOn; static volatile DWORD gRigPitchAt; static volatile float gRigPitchGain = 0.06f;
static uint8_t* gHeadOffMesh; static void ShowHead();
static volatile bool gDirectorCam, gCinHold; static DWORD gRigChangeAt; static DWORD gDirectorAt, gCinSceneAt;
static volatile bool gMashMove, gLedgeMove; static DWORD gLedgeAt; static volatile bool gQteMove; static const char* gQteName; static volatile bool gScenePlay, gSceneRaw, gSceneHint; static DWORD gKillAt;
static uint8_t* gGrenWarnFn;
static volatile bool gHeadFollowMove; static uint32_t gAimRetMask;
static volatile bool gThermalMove, gWinchedMove;
static volatile bool gNoPointer, gRepairMove, gStruggleMove, gEnterRigMove, gAnimMove, gRigToolMove, gTwistMove; static int gHeadName; static volatile float gAnimBack = 20.f; static volatile bool gAnimViewBack;
static std::vector<uint8_t*> gMoveStart, gMoveEnd; static int oMoveOwner = -1, oRotation = -1, oPlayerInput = -1, oUsingPad = -1; static uint32_t mUsingPad; static uint8_t* gSetPadFn; static int oIgnoreLook = -1;
static int gBaseYaw; static int oSnowTpl = -1, oAttachArr = -1, oCompOwner = -1;
static V3 gBaseLoc;
static uint32_t gViewCalls, gAimCalls, gFovCalls, gPostCalls, gPeCalls, gUnderflow, gHandSet;
static uint8_t* gLastPawn; static uint8_t* gWeaponMesh; static int gCoverLog; static V3 gBaseNow; static float gAfterForce[3];
static float gFovDeg = 90.f;
static VrFov gSrc{ -1, 1, 1, -1 };

static void ComputeFov() {
  float m = 1.0f;
  for (int e = 0; e < 2; e++) { VrFov f = S->fov[e]; float t[4] = { -f.l, f.r, f.u, -f.d }; for (float v : t) if (v > m) m = v; }
  m *= 1.03f;
  float sb = SideBand();
  gSrc = { -m * sb, m * sb, m, -m };
  gFovDeg = 2.f * atanf(m * gAspect) * 57.29578f;
  { static float lastLogged; if (fabsf(gFovDeg - lastLogged) > 0.5f) { lastLogged = gFovDeg; Log("game field of view %.1f deg: largest eye tangent %.3f (%.1f deg), picture aspect %.3f, side band %.3f", gFovDeg, m / 1.03f, atanf(m / 1.03f) * 57.29578f, gAspect, sb); } }
}

static void ShowHead() {
  if (!gHeadOffMesh) return;
  if (F.unhideBone && gHeadName && Alive(gHeadOffMesh)) { struct { int n[2]; int opt; int pad[3]; } q{}; q.n[0] = gHeadName; CallFn(gHeadOffMesh, F.unhideBone, &q); }
  gHeadOffMesh = nullptr;
}
static const char* const kHideBones[] = { "JO_Fur_A", "JO_L_Fur_C", "JO_R_Fur_C", "JO_satchel", "JO_can1", "JO_can2", "JO_can3", "JO_can4", "JO_powerTube" };
static const int kHideBoneN = sizeof(kHideBones) / sizeof(kHideBones[0]);
static int gHideBoneName[kHideBoneN];
static void BoneVisibility(uint8_t* mesh, bool hide) {
  uint8_t* fn = hide ? F.hideBone : F.unhideBone; if (!fn || !mesh) return;
  for (int i = 0; i < kHideBoneN; i++) { if (!gHideBoneName[i]) continue; struct { int n[2]; int opt; int pad[3]; } q{}; q.n[0] = gHideBoneName[i]; CallFn(mesh, fn, &q); }
}
static int oHUD = -1;
static volatile bool gLatchPose = true;
static volatile float gSnowDist = 250.f; static bool gSnowFull = true, gSnowAbs; static uint8_t* gLastPC; static volatile int gSnowLod = 1; static uint8_t* gSetLodFn;
static volatile float gRigForward = 70.f, gRigUp = 30.f; static DWORD gOutsideUntil; static volatile int gOutsideIn = 500, gOutsideOut = 2000; static DWORD gYawLogUntil;
static uint8_t* gRigTry;
static uint8_t* gRigMesh;
static uint8_t* gHidden[32]; static bool gWasHidden[32]; static int oHiddenGame = -1; static uint32_t mHiddenGame; static int gHiddenN; static uint32_t gHideTick; static bool gLoggedComps;
struct HoldLamp { uint8_t* c; int idx; float b; DWORD since; uint32_t fights; bool off; }; static HoldLamp gHoldL[16]; static int gHoldN; static uint8_t* gSetLightFn; static uint8_t* gSetEnabledFn; static int gLightColorOff = -1, gBrightOff = -1, gLightFnOff = -1;
static uint32_t gHoldChk[2], gHoldSet[2];
static void HoldLamps(int where) {
  if (!gSetLightFn || gLightColorOff < 0 || gBrightOff < 0) return;
  if (!gSetEnabledFn) { gSetEnabledFn = FindByPath("Function", "Engine.LightComponent.SetEnabled"); Log("lamp switch-off through %p", gSetEnabledFn); if (!gSetEnabledFn) gSetEnabledFn = (uint8_t*)1; }
  DWORD nw = GetTickCount();
  for (int n = 0; n < gHoldN; ) { HoldLamp& H = gHoldL[n]; if (Obj(H.idx) != H.c) { H = gHoldL[--gHoldN]; continue; }
    if (H.off) { n++; continue; }
    if (!H.since) H.since = nw;
    float b = 0; Rd(H.c + gBrightOff, b); gHoldChk[where]++;
    if (fabsf(b - H.b) > 0.02f) { gHoldSet[where]++; H.fights++; struct { float b; uint32_t col; uint8_t* fn; int pad[4]; } q{}; q.b = H.b; Rd(H.c + gLightColorOff, q.col); if (gLightFnOff >= 0) Rd(H.c + gLightFnOff, q.fn); CallFn(H.c, gSetLightFn, &q);
    }
    if (nw - H.since > 2000) { if (H.fights > 60 && gSetEnabledFn != (uint8_t*)1) { int off[1] = { 0 }; CallFn(H.c, gSetEnabledFn, off); H.off = true; uint8_t* own = nullptr; if (oCompOwner >= 0) Rd(H.c + oCompOwner, own);
        Log("lamp switched off in 3D: it was changed %u times in 2 s although held (%s)", H.fights, own && Readable(own, 0x40) && ObjClass(own) ? ObjName(ObjClass(own)) : "-"); }
      H.since = nw; H.fights = 0; }
    n++; }
}
static int oAttachedFlag = -1; static uint32_t mAttachedFlag;
static bool CompUsable(uint8_t* c) {
  if (!Alive(c)) return false;
  if (oCompOwner >= 0) { uint8_t* own = nullptr; if (!Rd(c + oCompOwner, own) || !own || !Alive(own)) return false; }
  if (oAttachedFlag >= 0 && mAttachedFlag) { uint32_t f = 0; if (!Rd(c + oAttachedFlag, f) || !(f & mAttachedFlag)) return false; }
  return true;
}
static void HideBody(uint8_t* pawn) {
  if (oAll < 0 || !F.setNoSee || (gHideTick++ % 45)) return;
  uint8_t* data = nullptr; int num = 0; Rd(pawn + oAll, data); Rd(pawn + oAll + 4, num);
  if (!data || num <= 0 || num > 512) return;
  for (int i = 0; i < num; i++) {
    uint8_t* c = nullptr; Rd(data + i * 4, c); if (!c) continue;
    uint8_t* cl = ObjClass(c); if (!cl) continue;
    const char* cn = ObjName(cl);
    bool fx = strstr(cn, "ParticleSystemComponent") || strstr(cn, "LensFlare") || strstr(cn, "Sprite");
    if (fx && strstr(cn, "ParticleSystemComponent") && oSnowTpl >= 0) { uint8_t* tp = nullptr; Rd(c + oSnowTpl, tp); if (tp) { const char* tn = ObjName(tp); if (!strncmp(tn, "WS_", 3)) fx = false;
      char low[96]; int li = 0; for (; tn[li] && li < 95; li++) low[li] = (char)tolower((unsigned char)tn[li]); low[li] = 0;
      static const char* const keep[] = { "muz", "mzl", "mzfl", "flash", "shell", "eject", "tracer", "impact", "reload" }; for (const char* k : keep) if (strstr(low, k)) fx = false;
      if (strstr(low, "dnatagger")) fx = true; } }
    if (!strstr(cn, "MeshComponent") && !fx) continue;
    if (c == gWeaponMesh || c == gRigMesh || c == gRigTry || !CompUsable(c)) continue;
    bool known = false; for (int k = 0; k < gHiddenN; k++) if (gHidden[k] == c) known = true;
    bool wasHid = false; if (!known && oHiddenGame >= 0 && mHiddenGame) { uint32_t v = 0; if (Rd(c + oHiddenGame, v)) wasHid = (v & mHiddenGame) != 0; }
    if (F.setHidden) { int h[1] = { 1 }; CallFn(c, F.setHidden, h); }
    if (known || gHiddenN >= 32) continue;
    int a[1] = { 1 }; CallFn(c, F.setNoSee, a); gWasHidden[gHiddenN] = wasHid; gHidden[gHiddenN++] = c;
    { uint8_t* asset = nullptr; int ao = strstr(cn, "Skeletal") ? oSkelAsset : (strstr(cn, "Static") ? oStatAsset : (strstr(cn, "Particle") ? oSnowTpl : -1)); if (ao >= 0) Rd(c + ao, asset); Log("hiding %s asset %s", cn, asset ? ObjName(asset) : "none"); }
  }
  if (!gLoggedComps) Log("first person: %d meshes hidden on the first pass", gHiddenN);
  gLoggedComps = true;
}
static void ShowBody() {
  if (!gHiddenN || !F.setNoSee) return;
  for (int k = 0; k < gHiddenN; k++) { if (!CompUsable(gHidden[k])) continue;
    uint8_t* cl = ObjClass(gHidden[k]); if (cl && (strstr(ObjName(cl), "ParticleSystem") || strstr(ObjName(cl), "LensFlare") || strstr(ObjName(cl), "Sprite"))) continue;
    int a[1] = { 0 }; CallFn(gHidden[k], F.setNoSee, a); if (F.setHidden && !gWasHidden[k]) CallFn(gHidden[k], F.setHidden, a); }
  Log("body shown again (%d meshes)", gHiddenN); gHiddenN = 0;
}

struct M3 { V3 x, y, z; };
static V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Scale(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
static V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static V3 Norm(V3 a) { float l = sqrtf(Dot(a, a)); return l > 1e-5f ? Scale(a, 1.f / l) : a; }
static M3 RotM(Rot r) {
  float cp = cosf(Y2R(r.p)), sp = sinf(Y2R(r.p)), cy = cosf(Y2R(r.y)), sy = sinf(Y2R(r.y)), cr = cosf(Y2R(r.r)), sr = sinf(Y2R(r.r));
  return { { cp * cy, cp * sy, sp }, { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp }, { -(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp } };
}
static Rot MRot(const M3& m) { Rot o; o.y = R2U(atan2f(m.x.y, m.x.x)); o.p = R2U(atan2f(m.x.z, sqrtf(m.x.x * m.x.x + m.x.y * m.x.y))); o.r = R2U(atan2f(-m.y.z, m.z.z)); return o; }
static V3 MApply(const M3& m, V3 v) { return { m.x.x * v.x + m.y.x * v.y + m.z.x * v.z, m.x.y * v.x + m.y.y * v.y + m.z.y * v.z, m.x.z * v.x + m.y.z * v.y + m.z.z * v.z }; }
static M3 MMulInv(const M3& a, const M3& b) {
  M3 bt{ { b.x.x, b.y.x, b.z.x }, { b.x.y, b.y.y, b.z.y }, { b.x.z, b.y.z, b.z.z } };
  return { MApply(a, bt.x), MApply(a, bt.y), MApply(a, bt.z) };
}

static float gMuzzleLen = 40.f; static volatile float gWallDist = 5000.f;
static M3 gMuzzle{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }; static V3 gMuzzlePerp{ 0, 0, 0 };
static int gMuzName[2];
static volatile int gTrimP, gTrimY, gTrimR;
static void MeasureWeapon(uint8_t* w, uint8_t* m) {
  gMuzzle = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }; gMuzzlePerp = { 0, 0, 0 };
  uint8_t* cl = ObjClass(m); const char* cn = cl ? ObjName(cl) : "";
  int name[2] = { 0, 0 }; if (oMuzSock >= 0) { Rd(w + oMuzSock, name[0]); Rd(w + oMuzSock + 4, name[1]); }
  gMuzName[0] = name[0]; gMuzName[1] = name[1];
  if (!F.socket || !strstr(cn, "Skeletal") || oMuzSock < 0) { Log("weapon %s: no muzzle measurement (%s), assuming forward is X", ObjName(w), cn); return; }
  struct { int n[2]; float loc[3]; int rot[3]; int space; int ret; int pad[4]; } q{};
  q.n[0] = name[0]; q.n[1] = name[1]; q.space = 1;
  CallFn(m, F.socket, &q);
  V3 p{ q.loc[0], q.loc[1], q.loc[2] }; float len = sqrtf(Dot(p, p));
  Log("weapon %s (%s) socket %s found=%d local pos %.1f %.1f %.1f rot %d %d %d", ObjName(w), cn, NameStr(name[0]), q.ret, p.x, p.y, p.z, q.rot[0], q.rot[1], q.rot[2]);
  if (!q.ret) return;
  M3 s = RotM({ q.rot[0], q.rot[1], q.rot[2] });
  V3 lp{ Dot(p, s.x), Dot(p, s.y), Dot(p, s.z) };
  gMuzzlePerp = { 0, lp.y, lp.z };
  gMuzzleLen = lp.x > 5.f ? lp.x : 40.f;
  Log("weapon %s: muzzle in model axes %.1f %.1f %.1f", ObjName(w), lp.x, lp.y, lp.z);}
extern "C" { void* gUpdOrig; void LP3_EditPose(uint8_t* comp); }
__attribute__((naked)) static void HkMeshUpdate() { __asm__(
  "pushl %ecx\n pushl %edx\n movl 16(%esp),%eax\n pushl %eax\n call _LP3_EditPose\n addl $4,%esp\n popl %edx\n popl %ecx\n jmp *_gUpdOrig"); }
static M3 Mul3(const M3& a, const M3& b) { return { MApply(a, b.x), MApply(a, b.y), MApply(a, b.z) }; }
static M3 Trans3(const M3& a) { return { { a.x.x, a.y.x, a.z.x }, { a.x.y, a.y.y, a.z.y }, { a.x.z, a.y.z, a.z.z } }; }
static M3 QuatM(float x, float y, float z, float w) { return { { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w) }, { 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w) }, { 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) } }; }
static void MQuat(const M3& m, float* q) {
  float tr = m.x.x + m.y.y + m.z.z, s;
  if (tr > 0) { s = sqrtf(tr + 1) * 2; q[3] = 0.25f * s; q[0] = (m.y.z - m.z.y) / s; q[1] = (m.z.x - m.x.z) / s; q[2] = (m.x.y - m.y.x) / s; }
  else if (m.x.x > m.y.y && m.x.x > m.z.z) { s = sqrtf(1 + m.x.x - m.y.y - m.z.z) * 2; q[3] = (m.y.z - m.z.y) / s; q[0] = 0.25f * s; q[1] = (m.y.x + m.x.y) / s; q[2] = (m.z.x + m.x.z) / s; }
  else if (m.y.y > m.z.z) { s = sqrtf(1 + m.y.y - m.x.x - m.z.z) * 2; q[3] = (m.z.x - m.x.z) / s; q[0] = (m.y.x + m.x.y) / s; q[1] = 0.25f * s; q[2] = (m.z.y + m.y.z) / s; }
  else { s = sqrtf(1 + m.z.z - m.x.x - m.y.y) * 2; q[3] = (m.x.y - m.y.x) / s; q[0] = (m.z.x + m.x.z) / s; q[1] = (m.z.y + m.y.z) / s; q[2] = 0.25f * s; }
}
static int oL2W = -1, oSB = -1, oMO = -1, gRigBone = -1, gRigBones; static volatile bool gRigOn; static M3 gRigWantR; static V3 gRigWantP; static uint32_t gRigEdits; static DWORD gRigLog;
static const M3 kWeaponBoneToGun{ { 0, 0, 1 }, { -1, 0, 0 }, { 0, -1, 0 } };
enum { BK_BODY, BK_UP0, BK_LOW0, BK_HAND0, BK_UP1, BK_LOW1, BK_HAND1 };
static std::vector<char> gRigKind; static std::vector<float> gRigCopy; static int gBoneSh[2], gBoneEl[2], gBoneWr[2], gBoneNeck;
static V3 gGripP, gDiagGrip; static M3 gGripR;
static void DefaultGrip() { gGripP = { 7.0f, 10.5f, -7.6f }; gGripR = Mul3(Trans3(QuatM(-0.397f, -0.064f, -0.041f, 0.915f)), QuatM(-0.147f, -0.277f, 0.899f, -0.305f)); }
static volatile bool gWeaponLeftL;
static int gBoneAttachL = -1, gBoneMid[2], gBoneThumb[2], gBoneRoll[2][3]; static float gHandK[3] = { 0, 0, 0 };
static std::vector<char> gRigHeadBone; static volatile float gHeadBack = 8.f;
static volatile float gTorsoBack = 18.f, gTorsoDown = 25.f;
static V3 gRigHead, gRigFwd, gRigLeftP; static M3 gRigLeftR; static volatile bool gRigLeftOk; static float gLeftOnGun = 1.f, gRigStretch[2], gRigLeftDist; static int gBoneFinger[4][4], gBoneThumbs[3]; static bool gFingersOk; static int gBoneFingerR[4][4], gBoneThumbsR[3]; static bool gFingersROk;
static M3 Turn(V3 axis, float ang) {
  float c = cosf(ang), s = sinf(ang), t = 1 - c; V3 a = axis;
  return { { t * a.x * a.x + c, t * a.x * a.y + s * a.z, t * a.x * a.z - s * a.y }, { t * a.x * a.y - s * a.z, t * a.y * a.y + c, t * a.y * a.z + s * a.x }, { t * a.x * a.z + s * a.y, t * a.y * a.z - s * a.x, t * a.z * a.z + c } };
}
static M3 Arc(V3 from, V3 to) {
  V3 ax = Cross(from, to); float l = sqrtf(Dot(ax, ax)), co = Dot(from, to);
  if (l < 1e-5f) return { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
  ax = Scale(ax, 1.f / l); float ang = atan2f(l, co);
  M3 a = Turn(ax, ang), b = Turn(ax, -ang);
  return Dot(MApply(a, from), to) >= Dot(MApply(b, from), to) ? a : b;
}
static M3 BlendRot(const M3& a, const M3& b, float k) {
  float qa[4], qb[4]; MQuat(a, qa); MQuat(b, qb);
  float dt = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3]; float sg = dt < 0 ? -1.f : 1.f;
  float q[4]; for (int i = 0; i < 4; i++) q[i] = qa[i] * (1 - k) + qb[i] * sg * k;
  float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); if (l < 1e-5f) return a;
  return QuatM(q[0] / l, q[1] / l, q[2] / l, q[3] / l);
}
static int gHeadIdx = -1; static uint8_t* gHeadMesh; static volatile float gAnimHeadZ; static volatile DWORD gAnimHeadAt; static float gHeadOff = -1.f, gHeadRef = -1.f; static const float kFixedEyeH = 79.f; static uint8_t* gHeadMeasureFor; static volatile float gEyeAboveHead = 9.f;
static bool HeadBoneZ(uint8_t* pawn, float& z) {
  uint8_t* mesh = nullptr; Rd(pawn + oMesh, mesh); if (!mesh || oSB < 0 || oL2W < 0 || !F.boneNames) return false;
  if (mesh != gHeadMesh) {
    gHeadMesh = mesh; gHeadIdx = -1;
    struct { uint8_t* data; int num, max; int pad[4]; } arr{}; CallFn(mesh, F.boneNames, &arr);
    for (int i = 0; i < arr.num && arr.data; i++) { int nm[2]; if (Rd(arr.data + i * 8, nm) && !strcmp(NameStr(nm[0]), "JO_head")) { gHeadIdx = i; break; } }
  }
  if (gHeadIdx < 0) return false;
  if (gRigOn && gRigMesh == mesh) { if (GetTickCount() - gAnimHeadAt > 300) return false; z = gAnimHeadZ; return true; }
  uint8_t* sb = nullptr; int sn = 0; Rd(mesh + oSB, sb); Rd(mesh + oSB + 4, sn); if (!sb || gHeadIdx >= sn) return false;
  float m[16], b[8]; if (!Rd(mesh + oL2W, m) || !Rd(sb + gHeadIdx * 32, b)) return false;
  z = m[14] + m[2] * b[4] + m[6] * b[5] + m[10] * b[6]; return true;
}
static bool HeadBonePos(uint8_t* pawn, V3& p) {
  float z; if (!HeadBoneZ(pawn, z)) return false; uint8_t* mesh = nullptr; Rd(pawn + oMesh, mesh); uint8_t* sb = nullptr; Rd(mesh + oSB, sb); if (!sb) return false;
  float m[16], b[8]; if (!Rd(mesh + oL2W, m) || !Rd(sb + gHeadIdx * 32, b)) return false;
  p = { m[12] + m[0] * b[4] + m[4] * b[5] + m[8] * b[6], m[13] + m[1] * b[4] + m[5] * b[5] + m[9] * b[6], z }; return true;
}
static void EditPoseOnce(uint8_t* comp);
extern "C" void LP3_EditPose(uint8_t* comp) {
  if (!gRigOn || comp != gRigMesh || gRigBone < 0 || oSB < 0) { EditPoseOnce(comp); return; }
  uint8_t* d = *(uint8_t**)(comp + oSB); int num = *(int*)(comp + oSB + 4); if (!d || num <= 0 || num > 512) { EditPoseOnce(comp); return; }
  static uint8_t orig[512 * 32], wrote[512 * 32]; static int have; size_t bytes = (size_t)num * 32;
  if (have == num && !memcmp(d, wrote, bytes)) memcpy(d, orig, bytes); else memcpy(orig, d, bytes);
  EditPoseOnce(comp);
  memcpy(wrote, d, bytes); have = num;
}
static void EditPoseOnce(uint8_t* comp) {
  if (!gRigOn || comp != gRigMesh || gRigBone < 0) return;
  uint8_t* d = *(uint8_t**)(comp + oSB); int num = *(int*)(comp + oSB + 4);
  if (!d || num != gRigBones || (int)gRigKind.size() != num) return;
  float m[16]; memcpy(m, comp + oL2W, 64);
  V3 ax = { m[0], m[1], m[2] }, ay = { m[4], m[5], m[6] }, az = { m[8], m[9], m[10] }, cp{ m[12], m[13], m[14] };
  float sc = sqrtf(Dot(ax, ax)); if (sc < 0.001f) return;
  M3 c{ Scale(ax, 1.f / sc), Scale(ay, 1.f / sc), Scale(az, 1.f / sc) }, ct = Trans3(c);
  auto ToComp = [&](V3 w) { return Scale(MApply(ct, Sub(w, cp)), 1.f / sc); };
  gRigCopy.resize(num * 8); memcpy(gRigCopy.data(), d, num * 32);
  const float* o = gRigCopy.data();
  auto P = [&](int i) { const float* a = o + i * 8; return V3{ a[4], a[5], a[6] }; };
  auto R = [&](int i) { const float* a = o + i * 8; return QuatM(a[0], a[1], a[2], a[3]); };
  if (gHeadIdx >= 0 && gHeadIdx < num && gHeadMesh == comp) { V3 hw = MApply(c, Scale(P(gHeadIdx), sc)); gAnimHeadZ = cp.z + hw.z; gAnimHeadAt = GetTickCount(); }
  M3 wantC = Mul3(ct, gRigWantR); V3 wantPc = ToComp(gRigWantP);
  V3 p0 = P(gRigBone);
  M3 gunTurn = Mul3(wantC, Trans3(Mul3(R(gRigBone), kWeaponBoneToGun)));
  V3 handP[2]; M3 handT[2];
  for (int h = 0; h < 2; h++) { handT[h] = gunTurn; V3 q = MApply(gunTurn, Sub(P(gBoneWr[h]), p0)); handP[h] = { wantPc.x + q.x, wantPc.y + q.y, wantPc.z + q.z }; }
  static float animOpen; float wantOpen = 0.f;
  if (gBoneAttachL >= 0) {
    M3 rw0 = R(gRigBone), rt = Trans3(rw0);
    V3 nowP = MApply(rt, Sub(P(gBoneAttachL), p0)); float gripLen = sqrtf(Dot(nowP, nowP));
    { static bool off; off = off ? gripLen > 16.f : gripLen > 22.f; wantOpen = off ? 1.f : 0.f; }
    if (wantOpen < 0.5f && gripLen <= 18.f) {
      gGripP = { gGripP.x + (nowP.x - gGripP.x) * 0.02f, gGripP.y + (nowP.y - gGripP.y) * 0.02f, gGripP.z + (nowP.z - gGripP.z) * 0.02f };
      gGripR = BlendRot(gGripR, Mul3(rt, R(gBoneAttachL)), 0.02f);
    }
    gDiagGrip = nowP;
    V3 gl = gGripP; M3 gr = gGripR;
    V3 q = MApply(gunTurn, MApply(rw0, gl)); handP[0] = { wantPc.x + q.x, wantPc.y + q.y, wantPc.z + q.z };
    handT[0] = Mul3(Mul3(gunTurn, Mul3(rw0, gr)), Trans3(R(gBoneWr[0])));
  }
  animOpen += (wantOpen - animOpen) * 0.15f;
  bool lOk = gRigLeftOk; V3 lc = ToComp(gRigLeftP);
  if (gHandK[0] == 0.f) {
    M3 rl = Trans3(R(gBoneWr[0])), rr = Trans3(R(gBoneWr[1]));
    V3 ml = MApply(rl, Sub(P(gBoneMid[0]), P(gBoneWr[0]))), mr = MApply(rr, Sub(P(gBoneMid[1]), P(gBoneWr[1])));
    V3 tl = MApply(rl, Sub(P(gBoneThumb[0]), P(gBoneWr[0]))), tr = MApply(rr, Sub(P(gBoneThumb[1]), P(gBoneWr[1])));
    float sx = ml.x * mr.x + tl.x * tr.x, sy = ml.y * mr.y + tl.y * tr.y, sz = ml.z * mr.z + tl.z * tr.z;
    gHandK[0] = sx >= 0 ? 1.f : -1.f; gHandK[1] = sy >= 0 ? 1.f : -1.f; gHandK[2] = sz >= 0 ? 1.f : -1.f;
    if (gHandK[0] * gHandK[1] * gHandK[2] > 0) { float ax0 = fabsf(sx), ay0 = fabsf(sy), az0 = fabsf(sz); if (ax0 <= ay0 && ax0 <= az0) gHandK[0] = -gHandK[0]; else if (ay0 <= az0) gHandK[1] = -gHandK[1]; else gHandK[2] = -gHandK[2]; }
  }
  auto MirM = [&](const M3& f) { return M3{ { f.x.x * gHandK[0], -f.x.y * gHandK[0], f.x.z * gHandK[0] }, { f.y.x * gHandK[1], -f.y.y * gHandK[1], f.y.z * gHandK[1] }, { f.z.x * gHandK[2], -f.z.y * gHandK[2], f.z.z * gHandK[2] } }; };
  if (gWeaponLeftL) {
    M3 gunT = Trans3(wantC);
    auto MirP = [&](V3 p) { V3 r = MApply(gunT, Sub(p, wantPc)); r.y = -r.y; V3 q = MApply(wantC, r); return V3{ wantPc.x + q.x, wantPc.y + q.y, wantPc.z + q.z }; };
    M3 frR = Mul3(gunT, Mul3(handT[1], R(gBoneWr[1]))), frL = Mul3(gunT, Mul3(handT[0], R(gBoneWr[0])));
    V3 gripP = MirP(handP[1]); M3 gripT = Mul3(Mul3(wantC, MirM(frR)), Trans3(R(gBoneWr[0])));
    {
      V3 rg = MApply(gunT, Sub(handP[1], wantPc)), rs = MApply(gunT, Sub(handP[0], wantPc)); float cm = sc > 0.01f ? 1.f / sc : 1.f;
      V3 f = MApply(wantC, { rs.x > rg.x ? cm : -cm, 0, 0 }); gripP = { gripP.x + f.x, gripP.y + f.y, gripP.z + f.z }; }
    V3 supP = MirP(handP[0]); M3 supT = Mul3(Mul3(wantC, MirM(frL)), Trans3(R(gBoneWr[1])));
    if (lOk) {
      M3 lr = Mul3(ct, gRigLeftR);
      V3 relR = MApply(gunT, Sub(handP[1], wantPc)); V3 off = MApply(lr, relR);
      V3 rw{ lc.x + off.x, lc.y + off.y, lc.z + off.z }; M3 freeT = Mul3(Mul3(lr, frR), Trans3(R(gBoneWr[1])));
      { V3 gp = Sub(rw, supP); float dist = sqrtf(Dot(gp, gp)) * sc; gRigLeftDist = dist; float want = gLeftOnGun > 0.5f ? (dist < 15.f ? 1.f : 0.f) : (dist < 10.f ? 1.f : 0.f); gLeftOnGun += (want - gLeftOnGun) * 0.15f; }
      if (gLeftOnGun < 0.995f) { float k = gLeftOnGun; supP = { rw.x + (supP.x - rw.x) * k, rw.y + (supP.y - rw.y) * k, rw.z + (supP.z - rw.z) * k }; supT = BlendRot(freeT, supT, k); }
    } else gLeftOnGun += (1.f - gLeftOnGun) * 0.15f;
    handP[0] = gripP; handT[0] = gripT; handP[1] = supP; handT[1] = supT;
  }
  else if (lOk) {
    M3 lr = Mul3(ct, gRigLeftR);
    M3 gunT = Trans3(wantC);
    M3 fr = Mul3(gunT, Mul3(gunTurn, R(gBoneWr[1])));
    M3 mir{ { fr.x.x * gHandK[0], -fr.x.y * gHandK[0], fr.x.z * gHandK[0] }, { fr.y.x * gHandK[1], -fr.y.y * gHandK[1], fr.y.z * gHandK[1] }, { fr.z.x * gHandK[2], -fr.z.y * gHandK[2], fr.z.z * gHandK[2] } };
    M3 freeT = Mul3(Mul3(lr, mir), Trans3(R(gBoneWr[0])));
    V3 relR = MApply(gunT, Sub(handP[1], wantPc)); V3 off = MApply(lr, { relR.x, -relR.y, relR.z });
    V3 lw{ lc.x + off.x, lc.y + off.y, lc.z + off.z };
    { V3 gp = Sub(lw, handP[0]); float dist = sqrtf(Dot(gp, gp)) * sc; gRigLeftDist = dist; float want = gLeftOnGun > 0.5f ? (dist < 15.f ? 1.f : 0.f) : (dist < 10.f ? 1.f : 0.f); gLeftOnGun += (want - gLeftOnGun) * 0.15f; }
    if (gLeftOnGun < 0.995f) {
      float k = gLeftOnGun;
      handP[0] = { lw.x + (handP[0].x - lw.x) * k, lw.y + (handP[0].y - lw.y) * k, lw.z + (handP[0].z - lw.z) * k };
      handT[0] = BlendRot(freeT, handT[0], k);
    }
  } else gLeftOnGun += (1.f - gLeftOnGun) * 0.15f;
  V3 up = Norm(MApply(ct, { 0, 0, 1 })), fw = MApply(ct, gRigFwd); fw = Norm(Sub(fw, Scale(up, Dot(fw, up))));
  V3 across = Sub(P(gBoneSh[0]), P(gBoneSh[1])); V3 fwNow = Norm(Cross(up, across)); fwNow = Norm(Sub(fwNow, Scale(up, Dot(fwNow, up))));
  M3 bodyT = Arc(fwNow, fw);
  V3 neckW{ gRigHead.x - gRigFwd.x * gTorsoBack, gRigHead.y - gRigFwd.y * gTorsoBack, gRigHead.z - gTorsoDown };
  V3 neckC = ToComp(neckW), neck0 = P(gBoneNeck);
  auto Body = [&](V3 p) { V3 q = MApply(bodyT, Sub(p, neck0)); return V3{ neckC.x + q.x, neckC.y + q.y, neckC.z + q.z }; };
  V3 outAx = Norm(MApply(bodyT, across));
  V3 elbowP[2], shP[2], foreU[2]; M3 upT[2], lowT[2]; float twist[2] = { 0, 0 };
  for (int h = 0; h < 2; h++) {
    V3 s0 = P(gBoneSh[h]), e0 = P(gBoneEl[h]), w0 = P(gBoneWr[h]);
    float l1 = sqrtf(Dot(Sub(e0, s0), Sub(e0, s0))), l2 = sqrtf(Dot(Sub(w0, e0), Sub(w0, e0)));
    V3 sNew = Body(s0); shP[h] = sNew;
    V3 sw = Sub(handP[h], sNew); float dist = sqrtf(Dot(sw, sw)); if (dist < 1.f) dist = 1.f; V3 dir = Scale(sw, 1.f / dist);
    float reach = l1 + l2; gRigStretch[h] = dist / reach;
    float k = dist > reach * 0.995f ? dist / (reach * 0.995f) : 1.f;
    float a1 = l1 * k, a2 = l2 * k;
    float along = (a1 * a1 - a2 * a2 + dist * dist) / (2 * dist); float hh = a1 * a1 - along * along; hh = hh > 0 ? sqrtf(hh) : 0;
    V3 pole = Sub(Scale(up, -1.f), Scale(fw, 0.2f)); pole = { pole.x + outAx.x * (h == 0 ? 0.45f : -0.45f), pole.y + outAx.y * (h == 0 ? 0.45f : -0.45f), pole.z + outAx.z * (h == 0 ? 0.45f : -0.45f) };
    pole = Norm(Sub(pole, Scale(dir, Dot(pole, dir))));
    V3 eNew{ sNew.x + dir.x * along + pole.x * hh, sNew.y + dir.y * along + pole.y * hh, sNew.z + dir.z * along + pole.z * hh };
    elbowP[h] = eNew;
    upT[h] = Arc(Norm(Sub(e0, s0)), Norm(Sub(eNew, sNew)));
    lowT[h] = Arc(Norm(Sub(w0, e0)), Norm(Sub(handP[h], eNew)));
    V3 f0 = Norm(Sub(w0, e0)), u = Norm(Sub(handP[h], eNew)); V3 ref = Cross(f0, { 0, 1, 0 }); if (Dot(ref, ref) < 0.01f) ref = Cross(f0, { 1, 0, 0 }); ref = Norm(ref);
    V3 va = MApply(lowT[h], ref), vb = MApply(handT[h], ref); va = Norm(Sub(va, Scale(u, Dot(va, u)))); vb = Norm(Sub(vb, Scale(u, Dot(vb, u))));
    float tw = atan2f(sqrtf(Dot(Cross(va, vb), Cross(va, vb))), Dot(va, vb));
    M3 tp = Turn(u, tw), tn = Turn(u, -tw); float sign = Dot(MApply(tp, va), vb) >= Dot(MApply(tn, va), vb) ? 1.f : -1.f;
    twist[h] = tw * sign; foreU[h] = u;
  }
  for (int i = 0; i < num; i++) {
    float* a = (float*)(d + i * 32); int kind = gRigKind[i]; V3 pos = P(i); M3 rot = R(i), t; V3 q;
    if (kind == BK_BODY) { t = bodyT; q = Body(pos); if (gRigHeadBone[i]) { float hb = gHeadBack / sc; q = { q.x - fw.x * hb, q.y - fw.y * hb, q.z - fw.z * hb }; } }
    else {
      int h = kind >= BK_UP1 ? 1 : 0; int part = kind - (h ? BK_UP1 : BK_UP0);
      if (part == 0) { t = upT[h]; V3 v = MApply(t, Sub(pos, P(gBoneSh[h]))); q = { shP[h].x + v.x, shP[h].y + v.y, shP[h].z + v.z }; }
      else if (part == 1) {
        V3 v = MApply(lowT[h], Sub(pos, P(gBoneEl[h]))); q = { elbowP[h].x + v.x, elbowP[h].y + v.y, elbowP[h].z + v.z };
        float f = i == gBoneEl[h] ? 0.25f : (i == gBoneRoll[h][0] ? 0.5f : (i == gBoneRoll[h][1] ? 0.75f : 1.f));
        t = Mul3(Turn(foreU[h], twist[h] * f), lowT[h]);
      }
      else { t = handT[h]; V3 v = MApply(t, Sub(pos, P(gBoneWr[h]))); q = { handP[h].x + v.x, handP[h].y + v.y, handP[h].z + v.z }; }
    }
    MQuat(Mul3(t, rot), a); a[4] = q.x; a[5] = q.y; a[6] = q.z;
  }
  if (gWeaponLeftL && gFingersOk && gFingersROk) {
    M3 rwT = Trans3(R(gBoneWr[1])); V3 pw = P(gBoneWr[1]); M3 fl = Mul3(handT[0], R(gBoneWr[0])); V3 pl = handP[0]; const float* K = gHandK;
    auto Put = [&](int li, int ri) { M3 m = Mul3(rwT, R(ri)); V3 pr = MApply(rwT, Sub(P(ri), pw));
      m.x.x *= K[0] * K[0]; m.x.y *= K[0] * K[1]; m.x.z *= K[0] * K[2]; m.y.x *= K[1] * K[0]; m.y.y *= K[1] * K[1]; m.y.z *= K[1] * K[2]; m.z.x *= K[2] * K[0]; m.z.y *= K[2] * K[1]; m.z.z *= K[2] * K[2];
      V3 q = MApply(fl, { pr.x * K[0], pr.y * K[1], pr.z * K[2] }); float* a = (float*)(d + li * 32); MQuat(Mul3(fl, m), a); a[4] = pl.x + q.x; a[5] = pl.y + q.y; a[6] = pl.z + q.z; };
    for (int j = 0; j < 4; j++) for (int b = 0; b < 4; b++) Put(gBoneFinger[j][b], gBoneFingerR[j][b]);
    for (int b = 0; b < 3; b++) Put(gBoneThumbs[b], gBoneThumbsR[b]);
  }
  float curl = gWeaponLeftL ? 0.f : (1.f - gLeftOnGun) + gLeftOnGun * animOpen * 2.2f;
  if (gFingersOk && curl > 0.005f) {
    auto GP = [&](int i) { float* a = (float*)(d + i * 32); return V3{ a[4], a[5], a[6] }; };
    auto TurnChain = [&](const int* list, int cnt, V3 piv, const M3& rot) { for (int n = 0; n < cnt; n++) { float* a = (float*)(d + list[n] * 32); M3 r = QuatM(a[0], a[1], a[2], a[3]); V3 v = MApply(rot, Sub({ a[4], a[5], a[6] }, piv)); MQuat(Mul3(rot, r), a); a[4] = piv.x + v.x; a[5] = piv.y + v.y; a[6] = piv.z + v.z; } };
    V3 w = GP(gBoneWr[0]), fdir = Norm(Sub(GP(gBoneFinger[1][1]), GP(gBoneFinger[1][0]))), acr = Norm(Sub(GP(gBoneFinger[0][0]), GP(gBoneFinger[3][0])));
    V3 n = Norm(Cross(acr, fdir)); if (Dot(n, Sub(GP(gBoneThumbs[0]), w)) < 0) n = Scale(n, -1.f);
    V3 axis = Norm(Cross(fdir, n)); float k = curl;
    static const float ang[3] = { 0.40f, 0.50f, 0.35f };
    for (int j = 0; j < 4; j++) for (int b = 1; b < 4; b++) TurnChain(&gBoneFinger[j][b], 4 - b, GP(gBoneFinger[j][b]), Turn(axis, ang[b - 1] * k));
    for (int b = 0; b < 2; b++) TurnChain(&gBoneThumbs[b], 3 - b, GP(gBoneThumbs[b]), Turn(axis, 0.2f * k));
  }
  gRigEdits++;
}
static bool InitRig(uint8_t* mesh) {
  if (oL2W < 0 || oSB < 0 || oMO < 0 || !F.boneNames) { Log("arms: properties missing, arms stay hidden"); return false; }
  struct { uint8_t* data; int num, max; int pad[4]; } arr{}; CallFn(mesh, F.boneNames, &arr);
  gRigBones = arr.num; gRigBone = -1; gRigKind.assign(arr.num, BK_BODY); gBoneNeck = -1; gRigHeadBone.assign(arr.num, 0);
  { int fingers = 0, fingersR = 0; std::map<int, int> byName; std::vector<int> names(arr.num), par(arr.num, -1); gBoneSh[0] = gBoneSh[1] = gBoneEl[0] = gBoneEl[1] = gBoneWr[0] = gBoneWr[1] = -1;
    for (int i = 0; i < arr.num; i++) { int nm[2]; Rd(arr.data + i * 8, nm); names[i] = nm[0]; byName[nm[0]] = i; const char* n = NameStr(nm[0]);
      if (!strcmp(n, "JO_Weapon")) gRigBone = i; if (!strcmp(n, "JO_Neck_A")) gBoneNeck = i; if (!strcmp(n, "JO_head")) gRigHeadBone[i] = 1;
      { static const char* const fn[4] = { "Fore", "Mid", "Ring", "Pinky" }; for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) { char nb[32]; sprintf(nb, "JO_L_%s_%c", fn[j], "ABCD"[k]); if (!strcmp(n, nb)) { gBoneFinger[j][k] = i; fingers++; } } for (int k = 0; k < 3; k++) { char nb[32]; sprintf(nb, "JO_L_Thumb_%c", "ABC"[k]); if (!strcmp(n, nb)) { gBoneThumbs[k] = i; fingers++; } }
        for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) { char nb[32]; sprintf(nb, "JO_R_%s_%c", fn[j], "ABCD"[k]); if (!strcmp(n, nb)) { gBoneFingerR[j][k] = i; fingersR++; } } for (int k = 0; k < 3; k++) { char nb[32]; sprintf(nb, "JO_R_Thumb_%c", "ABC"[k]); if (!strcmp(n, nb)) { gBoneThumbsR[k] = i; fingersR++; } } }
      if (!strcmp(n, "JO_L_WeaponAttach")) gBoneAttachL = i;
      if (!strcmp(n, "JO_L_Mid_A")) gBoneMid[0] = i; if (!strcmp(n, "JO_R_Mid_A")) gBoneMid[1] = i; if (!strcmp(n, "JO_L_Thumb_A")) gBoneThumb[0] = i; if (!strcmp(n, "JO_R_Thumb_A")) gBoneThumb[1] = i;
      if (!strcmp(n, "JO_L_ElbowRoll_A")) gBoneRoll[0][0] = i; if (!strcmp(n, "JO_L_ElbowRoll_B")) gBoneRoll[0][1] = i; if (!strcmp(n, "JO_L_ElbowRoll_C")) gBoneRoll[0][2] = i; if (!strcmp(n, "JO_R_ElbowRoll_A")) gBoneRoll[1][0] = i; if (!strcmp(n, "JO_R_ElbowRoll_B")) gBoneRoll[1][1] = i; if (!strcmp(n, "JO_R_ElbowRoll_C")) gBoneRoll[1][2] = i;
      if (!strcmp(n, "JO_L_shoulder")) gBoneSh[0] = i; if (!strcmp(n, "JO_R_shoulder")) gBoneSh[1] = i; if (!strcmp(n, "JO_L_Elbow")) gBoneEl[0] = i; if (!strcmp(n, "JO_R_Elbow")) gBoneEl[1] = i; if (!strcmp(n, "JO_L_Wrist")) gBoneWr[0] = i; if (!strcmp(n, "JO_R_Wrist")) gBoneWr[1] = i; }
    if (F.boneParent) for (int i = 0; i < arr.num; i++) { struct { int n[2]; int par[2]; int pad[2]; } pq{}; pq.n[0] = names[i]; CallFn(mesh, F.boneParent, &pq); auto it = byName.find(pq.par[0]); if (it != byName.end()) par[i] = it->second; }
    gFingersOk = fingers == 19; gFingersROk = fingersR == 19; Log("arms: %d of 19 left finger bones, %d of 19 right", fingers, fingersR);
    { int heads = 0; for (int i = 0; i < arr.num; i++) { if (par[i] >= 0 && gRigHeadBone[par[i]]) gRigHeadBone[i] = 1; if (gRigHeadBone[i]) heads++; } Log("arms: %d head bones", heads); }
    int count = 0;
    for (int h = 0; h < 2; h++) { int base = h ? BK_UP1 : BK_UP0;
      if (gBoneSh[h] < 0 || gBoneEl[h] < 0 || gBoneWr[h] < 0) { Log("arms: arm bones missing"); return false; }
      gRigKind[gBoneSh[h]] = base; gRigKind[gBoneEl[h]] = base + 1; gRigKind[gBoneWr[h]] = base + 2;
      for (int i = 0; i < arr.num; i++) { int pk = par[i] >= 0 ? gRigKind[par[i]] : BK_BODY; if (i != gBoneSh[h] && i != gBoneEl[h] && i != gBoneWr[h] && pk >= base && pk <= base + 2) gRigKind[i] = pk; }
    }
    for (int i = 0; i < arr.num; i++) if (gRigKind[i] != BK_BODY) count++;
    Log("arms: %d bones in the two arms, neck %d", count, gBoneNeck);
    if (gBoneNeck < 0) return false; }
  uint8_t* sb = nullptr; int sn = 0; Rd(mesh + oSB, sb); Rd(mesh + oSB + 4, sn);
  float sc = 0; if (sb && gRigBone >= 0) Rd(sb + gRigBone * 32 + 28, sc);
  Log("arms: %d bones, weapon bone %d, finished bones %d, bone scale %.2f", arr.num, gRigBone, sn, sc);
  if (gRigBone < 0 || sn != arr.num || sc < 0.5f || sc > 2.f) { Log("arms: bones not as expected, arms stay hidden"); return false; }
  static void* hooked = nullptr;
  uint8_t* mo = nullptr; void** vt = nullptr; void* fnU = nullptr; Rd(mesh + oMO, mo); if (mo) Rd(mo, vt); if (vt) Rd(vt + 4, fnU);
  if (hooked) { if (fnU && hooked != fnU) { Log("arms: a different mesh update function, arms stay hidden"); return false; } return true; }
  if (!fnU || (uint8_t*)fnU < gModBase || (uint8_t*)fnU >= gModBase + gModSize) { Log("arms: no mesh object yet, trying again"); return false; }
  if (MH_CreateHook(fnU, (void*)HkMeshUpdate, &gUpdOrig) != MH_OK || MH_EnableHook(fnU) != MH_OK) { Log("arms: hook failed, trying again"); return false; }
  hooked = fnU; Log("arms: hooked mesh update at +0x%x", (int)((uint8_t*)fnU - gModBase));
  return true;
}
static void HideFreedBody(uint8_t* b) {
  if (!b || !Alive(b)) return; int h[1] = { 1 };
  if (F.setNoSee) CallFn(b, F.setNoSee, h); if (F.setHidden) CallFn(b, F.setHidden, h);
  for (int k = 0; k < gHiddenN; k++) if (gHidden[k] == b) return;
  if (gHiddenN < 32) { gWasHidden[gHiddenN] = false; gHidden[gHiddenN++] = b; }
}
static void ReleaseRig() {
  gRigOn = false;
  if (gRigTry && gRigTry != gRigMesh) { BoneVisibility(gRigTry, false); HideFreedBody(gRigTry); }
  gRigTry = nullptr;
  if (!gRigMesh) return;
  BoneVisibility(gRigMesh, false); HideFreedBody(gRigMesh);
  gRigMesh = nullptr;
}
static void DriveRig(uint8_t* pawn, const M3& wantR, V3 wantP) {
  uint8_t* body = nullptr; Rd(pawn + oMesh, body); if (!body) return;
  { float bl[3] = {}, pl[3] = {}; if (oL2W >= 0) Rd(body + oL2W + 48, bl); Rd(pawn + oLoc, pl); float dx = bl[0] - pl[0], dy = bl[1] - pl[1];
    if (oL2W >= 0 && dx * dx + dy * dy > 200.f * 200.f) { static DWORD tl; if (GetTickCount() - tl > 3000) { tl = GetTickCount(); Log("arms: body %.0f away from the character, arms let go", sqrtf(dx * dx + dy * dy)); } if (gRigMesh || gRigTry) ReleaseRig(); return; } }
  static DWORD retryAt;
  if (body != gRigMesh) {
    if ((int32_t)(GetTickCount() - retryAt) < 0) return;
    ReleaseRig();
    gRigTry = body;
    { int no[1] = { 0 }; if (F.setHidden) CallFn(body, F.setHidden, no); if (F.setNoSee) CallFn(body, F.setNoSee, no); }
    for (int k = 0; k < gHiddenN; k++) if (gHidden[k] == body) { gHidden[k] = gHidden[--gHiddenN]; gWasHidden[k] = gWasHidden[gHiddenN]; break; }
    BoneVisibility(body, true);
    if (!InitRig(body)) { retryAt = GetTickCount() + 500; return; }
    gRigMesh = body;
    Log("arms: skeleton carried by the controller");
  }
  { static V3 rel{ 1, 0, 0 }; VrPose hr = S->headRel; V3 hf = ToUE(QRotV(hr, { 0, 0, -1 })); hf.z = 0; hf = Norm(hf); rel = Norm({ rel.x + (hf.x - rel.x) * 0.05f, rel.y + (hf.y - rel.y) * 0.05f, 0 }); gRigFwd = YawBy(rel, Y2R(gBaseYaw)); }
  { V3 ho = PoseOffset(S->headRel, gBaseYaw); gRigHead = { gBaseLoc.x + ho.x, gBaseLoc.y + ho.y, gBaseLoc.z + ho.z }; }
  { static DWORD at; if (!at || GetTickCount() - at > 2000) { at = GetTickCount() | 1;
      wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); wchar_t* sl = wcsrchr(p, L'\\'); char b[256] = {};
      if (sl) { wcscpy(sl + 1, L"lp3vr-hands.txt"); if (FILE* f = _wfopen(p, L"r")) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); } }
      _strlwr(b); bool wl = strstr(b, "weapon=left") != nullptr; if (wl != gWeaponLeftL) Log("arms: weapon held by the %s arm", wl ? "left" : "right"); gWeaponLeftL = wl; } }
  gRigLeftOk = S->ctrlValid[0] != 0; { VrPose la = S->aimRel[0]; V3 lo = PoseOffset(la, gBaseYaw); gRigLeftP = { gBaseLoc.x + lo.x, gBaseLoc.y + lo.y, gBaseLoc.z + lo.z }; gRigLeftR = RotM(PoseRot(la, gBaseYaw)); }
  gRigOn = false; gRigWantR = wantR; gRigWantP = wantP; gRigOn = true;
  if (GetTickCount() - gRigLog > 5000 && Exists(L"lp3vr-test.enable")) { gRigLog = GetTickCount(); Log("arms: %u skeleton moves, reach used left %.2f right %.2f, left hand on the weapon %.2f, %.0f cm from its place | grip bone in weapon frame %.1f %.1f %.1f, remembered %.1f %.1f %.1f", gRigEdits, gRigStretch[0], gRigStretch[1], gLeftOnGun, gRigLeftDist, gDiagGrip.x, gDiagGrip.y, gDiagGrip.z, gGripP.x, gGripP.y, gGripP.z); gRigEdits = 0; }
}
static int oForcedLod = -1, oMipFlags = -1; static uint32_t mMip;
static void ForceOneDetail(uint8_t* c) {
  if (!c) return; uint8_t* k = ObjClass(c); if (!k) return;
  if (oForcedLod >= 0 && strstr(ObjName(k), "SkeletalMesh")) *(int*)(c + oForcedLod) = 1;
  if (oMipFlags >= 0 && mMip) *(uint32_t*)(c + oMipFlags) |= mMip;
}
static void ForceDetail(uint8_t* pawn) {
  uint8_t* b = nullptr; Rd(pawn + oMesh, b); ForceOneDetail(b);
  if (oWeap >= 0 && oWMesh >= 0) { uint8_t* w = nullptr, *m = nullptr; Rd(pawn + oWeap, w); if (w) { Rd(w + oWMesh, m); ForceOneDetail(m); } }
}
static void ReleaseWeapon() {
  if (!gWeaponMesh) return;
  if (F.setAbs) { int a[3] = { 0, 0, 0 }; CallFn(gWeaponMesh, F.setAbs, a); }
  float z[3] = {}; int rz[3] = {};
  if (F.setTrans) CallFn(gWeaponMesh, F.setTrans, z);
  if (F.setRot) CallFn(gWeaponMesh, F.setRot, rz);
  gWeaponMesh = nullptr;
}
static volatile bool gSweep; static int gSweepStep, gSweepFrame; static DWORD gCheckT;
struct SweepPose { const char* n; int p, y, r; };
static const SweepPose kSweep[] = { {"forward",0,0,0}, {"up 45",8192,0,0}, {"up 80",14563,0,0}, {"down 45",-8192,0,0}, {"left 45",0,-8192,0}, {"right 45",0,8192,0}, {"left 90",0,-16384,0}, {"right 90",0,16384,0}, {"roll +45",0,0,8192}, {"roll -45",0,0,-8192}, {"up45 right45",8192,8192,0}, {"down45 left45 roll45",-8192,-8192,8192} };
static void CheckBarrel(uint8_t* m, Rot want, V3 origin, const char* tag) {
  if (!F.socket) return;
  struct { int n[2]; float loc[3]; int rot[3]; int space; int ret; int pad[4]; } q{};
  q.n[0] = gMuzName[0]; q.n[1] = gMuzName[1]; q.space = 0;
  CallFn(m, F.socket, &q);
  V3 tip = Sub({ q.loc[0], q.loc[1], q.loc[2] }, origin); float len = sqrtf(Dot(tip, tip));
  V3 w = RotM(want).x;
  float c = len > 0.01f ? Dot(Scale(tip, 1.f / len), w) : 0.f; if (c > 1) c = 1; if (c < -1) c = -1;
  V3 side = Sub(tip, Scale(w, Dot(tip, w)));
  Log("barrel %s: found=%d muzzle direction error %.1f deg, distance %.1f along, %.1f off the laser line, want %.2f %.2f %.2f", tag, q.ret, acosf(c) * 57.3f, Dot(tip, w), sqrtf(Dot(side, side)), w.x, w.y, w.z);
}
static uint32_t gTickSeen, gTraceSkips; static V3 gAimStart, gAimDir; static uint8_t* gAimPawn; static int oAmmoMag = -1, oAmmoTotal = -1; static uint32_t gTraceTick; static DWORD gTraceLog; static uint32_t gTraceHits, gTraceAll;
static void UpdateCrosshair(uint8_t* pawn, uint8_t* weapon, const VrPose& aim) {
  if (!S) return;
  int mag = -1, tot = -1; if (oAmmoMag >= 0) Rd(weapon + oAmmoMag, mag); if (oAmmoTotal >= 0) Rd(weapon + oAmmoTotal, tot);
  S->ammoMag = mag < 0 ? 0 : mag; S->ammoTotal = tot < 0 ? 0 : tot;
  V3 o = PoseOffset(aim, gBaseYaw);
  gAimStart = { gBaseLoc.x + o.x, gBaseLoc.y + o.y, gBaseLoc.z + o.z };
  gAimDir = RotM(PoseRot(aim, gBaseYaw)).x;
  gAimPawn = pawn;
}
static V3 gLaserEnd;
static void AimRotator(int* out);
static volatile bool gTagging;
static void TraceLaser() {
  if (!S || !gAimPawn || !F.trace2 || S->ammoMag < 0 || gWantMode != MODE_STEREO) return;
  V3 st = gAimStart, dir = gAimDir, from = st;
  V3 en{ st.x + dir.x * 5000.f, st.y + dir.y * 5000.f, st.z + dir.z * 5000.f };
  int* idx = (int*)(F.trace2 + 0x84); int saved = *idx;
  *idx = 0;
  void* hit = nullptr; V3 h{ 0, 0, 0 };
  for (int tries = 0; tries < 5; tries++) {
    uint8_t q[0x70] = {};
    memcpy(q + 0x18, &en, 12); memcpy(q + 0x24, &from, 12); *(int*)(q + 0x30) = 1;
    CallFn(gAimPawn, F.trace2, q);
    hit = *(void**)(q + 0x60); memcpy(&h, q, 12);
    if (!hit) break;
    uint8_t* hc = ObjClass((uint8_t*)hit);
    { const char* cn = hc ? ObjName(hc) : ""; bool zone = strstr(cn, "Trigger") || (strstr(cn, "Volume") && !strstr(cn, "Blocking"));
      if (!hc || !zone) break;
      static int lz; if (lz < 10 && !strstr(cn, "Trigger")) { lz++; Log("laser: invisible zone %s passed", cn); } }
    from = { h.x + dir.x * 5.f, h.y + dir.y * 5.f, h.z + dir.z * 5.f };
    hit = nullptr;
    gTraceSkips++;
  }
  if (!hit && gTraceSkips) {
    uint8_t q[0x70] = {};
    memcpy(q + 0x18, &en, 12); memcpy(q + 0x24, &st, 12);
    CallFn(gAimPawn, F.trace2, q);
    hit = *(void**)(q + 0x60); memcpy(&h, q, 12);
  }
  gTraceSkips = 0; gLaserEnd = hit ? h : en;
  if (gTagging && gLastPawn) { static int oAC = -2, oDir, oRot, oCA, oCP, oCT, oTS; if (oAC == -2) { oAC = PropOff("ObjectProperty", "SPGameFramework.SPGFPawn.AimController"); oDir = PropOff("StructProperty", "SPGameFramework.SPGFAimControlBase.WorldAimDir"); oRot = PropOff("StructProperty", "SPGameFramework.SPGFAimControlBase.WorldAimRotator");
      oCA = PropOff("ObjectProperty", "SPGameFramework.SPGFAimControlPlayerControlled.CachedCollisionActor"); oCP = PropOff("StructProperty", "SPGameFramework.SPGFAimControlPlayerControlled.CachedWorldCollisionPoint"); oCT = PropOff("FloatProperty", "SPGameFramework.SPGFAimControlPlayerControlled.CachedCollideTime"); oTS = PropOff("FloatProperty", "Engine.WorldInfo.TimeSeconds");
      Log("DNA tagger aim: controller %d, dir %d rot %d, kept actor %d point %d time %d, world time %d", oAC, oDir, oRot, oCA, oCP, oCT, oTS); }
    uint8_t* ac = nullptr; if (oAC >= 0) Rd(gLastPawn + oAC, ac);
    if (ac && Alive(ac) && oDir >= 0 && oCA >= 0 && oCP >= 0 && oCT >= 0) { memcpy(ac + oDir, &dir, 12); int ar[3]; AimRotator(ar); if (oRot >= 0) memcpy(ac + oRot, ar, 12);
      *(void**)(ac + oCA) = hit; memcpy(ac + oCP, &gLaserEnd, 12);
      uint8_t* wi = nullptr; if (oWI >= 0 && gLastPC && Alive(gLastPC)) Rd(gLastPC + oWI, wi); float ts = 0; if (wi && oTS >= 0 && Rd(wi + oTS, ts)) *(float*)(ac + oCT) = ts;
      static DWORD tL; if (GetTickCount() - tL > 3000) { tL = GetTickCount(); uint8_t* hc = hit ? ObjClass((uint8_t*)hit) : nullptr; Log("DNA tagger aim: laser on %s", hc ? ObjName(hc) : "nothing"); } } }
  *idx = saved;
  gTraceAll++;
  float dist = 50.f;
  { V3 dw = Sub(h, st); gWallDist = hit ? sqrtf(Dot(dw, dw)) : 5000.f; }
  if (hit) { gTraceHits++; V3 dd = Sub(h, st); dist = sqrtf(Dot(dd, dd)) / kUU; if (dist < 0.3f) dist = 0.3f; if (dist > 50.f) dist = 50.f; }  S->laserDist = dist;
  if (GetTickCount() - gTraceLog > 5000 && Exists(L"lp3vr-test.enable")) { gTraceLog = GetTickCount(); Log("crosshair: %.2f m, %u of %u traces hit, last hit %s at %.0f %.0f %.0f, ammo %d / %d", dist, gTraceHits, gTraceAll, hit ? ObjName((uint8_t*)hit) : "none", h.x, h.y, h.z, S->ammoMag, S->ammoTotal); gTraceHits = gTraceAll = 0; }
}
static float gWeapSetT[3]; static uint8_t* gWeapSetM;
static void DriveWeapon(uint8_t* pawn, const VrPose& aim, uint32_t valid) {
  if (!valid || oWeap < 0 || oWMesh < 0 || !F.setTrans || !F.setRot) return;
  uint8_t* w = nullptr; Rd(pawn + oWeap, w); if (!w) { if (S) S->ammoMag = -1; ReleaseWeapon(); ReleaseRig(); return; }
  uint8_t* m = nullptr; Rd(w + oWMesh, m);
  { static bool noMesh; if (!m != noMesh) { noMesh = !m; Log("weapon %s", noMesh ? "without a mesh (radio call): arms let go, body hidden" : "mesh back: arms carried again"); } }
  if (!m) { if (S) S->ammoMag = -1; ReleaseWeapon(); ReleaseRig(); return; }
  if (m != gWeaponMesh) {
    ReleaseWeapon();
    gWeaponMesh = m;
    MeasureWeapon(w, m);
    DefaultGrip();
    if (F.setAbs) { int a[3] = { 1, 1, 0 }; CallFn(m, F.setAbs, a); }
    { int no[1] = { 0 }; if (F.setHidden) CallFn(m, F.setHidden, no); if (F.setNoSee) CallFn(m, F.setNoSee, no); }
  }
  Rot ar = PoseRot(aim, gBaseYaw);
  if (gSweep) {
    const int count = sizeof(kSweep) / sizeof(kSweep[0]);
    const SweepPose& sp = kSweep[gSweepStep];
    ar = { sp.p, gBaseYaw + sp.y, sp.r };
    if (++gSweepFrame == 160) { V3 o0 = PoseOffset(aim, gBaseYaw); CheckBarrel(m, ar, { gBaseLoc.x + o0.x, gBaseLoc.y + o0.y, gBaseLoc.z + o0.z }, sp.n); gSweepFrame = 0; if (++gSweepStep >= count) { gSweep = false; gSweepStep = 0; Log("sweep finished"); } }
  } else if (GetTickCount() - gCheckT > 5000 && Exists(L"lp3vr-test.enable")) { gCheckT = GetTickCount(); { V3 o0 = PoseOffset(aim, gBaseYaw); CheckBarrel(m, ar, { gBaseLoc.x + o0.x, gBaseLoc.y + o0.y, gBaseLoc.z + o0.z }, "live"); } }
  ar.p += gTrimP; ar.y += gTrimY; ar.r += gTrimR;
  M3 comp = MMulInv(RotM(ar), gMuzzle);
  V3 off = PoseOffset(aim, gBaseYaw);
  V3 perp = MApply(comp, gMuzzlePerp);
  static float retract; { float wantBack = gMuzzleLen + 3.f - gWallDist; if (wantBack < 0) wantBack = 0; if (wantBack > 55.f) wantBack = 55.f; retract += (wantBack - retract) * 0.25f; }
  V3 back = Scale(comp.x, retract);
  float t[3] = { gBaseLoc.x + off.x - perp.x - back.x, gBaseLoc.y + off.y - perp.y - back.y, gBaseLoc.z + off.z - perp.z - back.z };
  Rot r = MRot(comp);
  int rr[3] = { r.p, r.y, r.r };
  gWeapSetT[0] = t[0]; gWeapSetT[1] = t[1]; gWeapSetT[2] = t[2]; gWeapSetM = m;
  CallFn(m, F.setTrans, t);
  CallFn(m, F.setRot, rr);
  DriveRig(pawn, comp, { t[0], t[1], t[2] });
  { static int oOwn = -2; if (oOwn == -2) oOwn = PropOff("ObjectProperty", "Engine.ActorComponent.Owner");
    uint8_t* own = nullptr; if (oOwn >= 0) Rd(m + oOwn, own); if (own && !Alive(own)) own = nullptr;
    { static int told; if (!told++) Log("weapon mesh owner %p (weapon %p, pawn %p, owner field %d)", own, w, pawn, oOwn); }
    static int noForce = -1; if (noForce < 0) { noForce = Exists(L"lp3vr-noforce.txt") ? 1 : 0; Log("weapon: immediate update %s", noForce ? "off (test switch)" : "on"); }
    static uint32_t nFix;
    if (F.forceUpd && own && !noForce) { int tr[2] = { 0, 1 }; CallFn(own, F.forceUpd, tr);
      float mx[16] = {}; Rd(m + 128, mx); float ddx = mx[12] - t[0], ddy = mx[13] - t[1], ddz = mx[14] - t[2];
      if (ddx * ddx + ddy * ddy + ddz * ddz > 9.f) {
        float t2[3] = { t[0] - ddx, t[1] - ddy, t[2] - ddz }; CallFn(m, F.setTrans, t2); CallFn(own, F.forceUpd, tr);
        float my[16] = {}; Rd(m + 128, my); float ex = my[12] - t[0], ey = my[13] - t[1], ez = my[14] - t[2];
        if (nFix++ % 500 == 0) Log("weapon in cover: drawn %.0f away, place shifted back, now %.1f away (%u frames so far)", sqrtf(ddx * ddx + ddy * ddy + ddz * ddz), sqrtf(ex * ex + ey * ey + ez * ez), nFix); } } }
  if (gCoverLog > 0) { float mx[16] = {}; Rd(m + 128, mx); gAfterForce[0] = mx[12]; gAfterForce[1] = mx[13]; gAfterForce[2] = mx[14]; }
  UpdateCrosshair(pawn, w, aim);
  gHandSet++;
}
static volatile const wchar_t* gPendAction; static const wchar_t* gHeldAction; static int gHeldFrames;
static void SendGameCommand(uint8_t* pc, const wchar_t* verb, const wchar_t* action) {
  if (!F.console) return;
  static wchar_t buf[64]; swprintf(buf, 64, L"%s %s", verb, action);
  struct { wchar_t* data; int num; int max; int writeLog; wchar_t* retData; int retNum; int retMax; } q{};
  q.data = buf; q.num = (int)wcslen(buf) + 1; q.max = q.num; q.writeLog = 0;
  CallFn(pc, F.console, &q);
  Log("command: %ls", buf);
}
static volatile bool gInPause, gPendLoad, gHavePawn, gPauseMenuUp, gXhReapply; static volatile float gStabDX, gStabDY; static volatile DWORD gStabAt; static uint8_t* gChkAimFn; static uint8_t *gFireLocLP, *gTraceCover, *gFireLocGren, *gFireLocGrenRot, *gGrenPredict, *gGrenVel; static int oActorOwner = -1; static std::vector<uint8_t*> gChkAimFns; static uint8_t *gPauseStartFn, *gPauseCloseFn, *gPauseObj, *gLoadNamedFn, *gCpTravelFn; static int gPauseObjIdx = -1, gLoadStage, gLoadWait; static uint8_t* gPauseTopFn; static void* gPauseTopSelf; static volatile bool gPauseOnTop = true; static volatile int gLoadSlot; static volatile int gPendSaveSlot = -99; static uint8_t *gSaveCpFn, *gSaveCpWorkFn, *gClientLoadCpFn, *gStartCpLoadFn;
static wchar_t gConsoleBuf[96]; static volatile bool gConsolePend;
static void RunConsoleLine(uint8_t* pc) { if (!gConsolePend || !F.console) return; gConsolePend = false;
  struct { wchar_t* data; int num; int max; int writeLog; wchar_t* retData; int retNum; int retMax; } q{}; q.data = gConsoleBuf; q.num = (int)wcslen(gConsoleBuf) + 1; q.max = q.num; q.writeLog = 0;
  CallFn(pc, F.console, &q); Log("console: %ls", gConsoleBuf); }
static int gDynPct = 100;
static void DynRes() {
  { static int off = -1; if (off < 0) { off = Exists(L"lp3vr-dynres.txt") ? 0 : 1; Log("picture size: %s", off ? "fixed at 100 percent" : "dynamic (lp3vr-dynres.txt)"); } if (off) return; }
  if (!S) return; static double t0; static uint32_t p0, x0; static double pace0; static int good, warm; double now = Now();
  if (!t0 || now - t0 > 5000.0) { t0 = now; p0 = gPairs; x0 = S->xrFrames; pace0 = gMsPace; warm = 0; return; }
  if (now - t0 < 1000.0) return;
  if (warm < 5) { warm++; t0 = now; p0 = gPairs; x0 = S->xrFrames; pace0 = gMsPace; return; }
  uint32_t dp = gPairs - p0, dx = S->xrFrames - x0; double slack = dp ? (gMsPace >= pace0 ? gMsPace - pace0 : gMsPace) / dp : 0; t0 = now; p0 = gPairs; x0 = S->xrFrames; pace0 = gMsPace;
  if (dx < 30) return;
  float r = (float)dp / (float)dx; int want = gDynPct;
  { static int nd; if (nd < 40) { nd++; Log("picture size check: %u pairs of %u headset frames, %.1f ms to spare, %d clean seconds", dp, dx, slack, good); } }
  if (r < 0.5f) { good = 0; return; }
  static int bad; if (r < 0.96f) { good = 0; if (++bad >= 2 && gDynPct > 90) { want = 90; bad = 0; } }
  else { bad = 0; if (r >= 0.99f && slack > 2.0) { if (++good >= 60 && gDynPct < 100) { want = 100; good = 0; } } else good = 0; }
  if (want != gDynPct) { gDynPct = want; swprintf(gConsoleBuf, 96, L"scale set ScreenPercentage %d", gDynPct); gConsolePend = true;
    Log("picture size: %d percent (pairs %u of %u headset frames, %.1f ms to spare per pair)", gDynPct, dp, dx, slack); }
}
static void RunGameCommands(uint8_t* pc) {
  RunConsoleLine(pc);
  if (gPendLoad && gStartCpLoadFn && !gLoadStage) { gPendLoad = false; gLoadStage = 1; }
  if (gLoadStage == 1) { int z[8] = {}; if (gPauseObj && gPauseCloseFn && Obj(gPauseObjIdx) == gPauseObj) { Log("save list: closing the pause menu before loading"); CallFn(gPauseObj, gPauseCloseFn, z); } gPauseMenuUp = false; gLoadStage = 2; gLoadWait = 12; }
  else if (gLoadStage == 2 && --gLoadWait <= 0) { gLoadStage = 0; gPauseMenuUp = false; bool ok = false;
    if (gLoadNamedFn) { static const wchar_t kName[] = L"SPCheckpoint0"; struct { const wchar_t* d; int n, mx; int slot; int ret; uint8_t loc[64]; } p{}; p.d = kName; p.n = p.mx = (int)wcslen(kName) + 1; p.slot = gLoadSlot; CallFn(pc, gLoadNamedFn, &p); ok = p.ret != 0; Log("save list: LoadCheckpointNamed(%ls, %d) gave %d", kName, gLoadSlot, p.ret); }
    if (!ok) { int z[8] = {}; Log("save list: the game's checkpoint load is started"); CallFn(pc, gStartCpLoadFn, z); } }
  if (gPendSaveSlot != -99 && gSaveCpFn) { int slot = gPendSaveSlot; gPendSaveSlot = -99; int a[8] = { slot }; float loc[3] = {}; if (oLoc >= 0 && gLastPawn) Rd(gLastPawn + oLoc, loc); Log("save test: SaveCheckpoint(%d) at %.0f %.0f %.0f", slot, loc[0], loc[1], loc[2]); CallFn(pc, gSaveCpFn, a); }
  if (gHeldAction && ++gHeldFrames > 24) { SendGameCommand(pc, L"ButtonRelease", gHeldAction); gHeldAction = nullptr; }
  if (!gHeldAction && gPendAction) { gHeldAction = (const wchar_t*)gPendAction; gPendAction = nullptr; gHeldFrames = 0; SendGameCommand(pc, L"ButtonPress", gHeldAction); }
}
struct SnowFx { uint8_t* c; int idx; }; static SnowFx gSnow[8]; static int gSnowN;
static void ReleaseSnow() {
  for (int i = 0; i < gSnowN; i++) if (Obj(gSnow[i].idx) == gSnow[i].c) { if (F.setAbs) { int a[3] = { 0, 0, 0 }; CallFn(gSnow[i].c, F.setAbs, a); } float z[3] = {}; if (F.setTrans) CallFn(gSnow[i].c, F.setTrans, z); }
  gSnowAbs = false; gSnowFull = true;
}
static inline uint8_t* ObjQ(int i) { return gObjects->data[i]; }
static inline uint8_t* ClassQ(uint8_t* o) { return *(uint8_t**)(o + oClass); }
struct ClassVerdict { uint8_t* cls[8192]; uint8_t yes[8192]; };
static bool ClassMatters(ClassVerdict& cv, uint8_t* k, bool (*test)(const char*)) {
  uint32_t h = ((uintptr_t)k >> 4) * 2654435761u >> 19;
  for (int p = 0; p < 16; p++) { uint32_t s = (h + p) & 8191; if (cv.cls[s] == k) return cv.yes[s] != 0; if (!cv.cls[s]) { cv.cls[s] = k; cv.yes[s] = test(ObjName(k)) ? 1 : 0; return cv.yes[s] != 0; } }
  return test(ObjName(k));
}
static bool HudClassTest(const char* cn) { return strstr(cn, "MusicPlayer") || strstr(cn, "Minimap") || strstr(cn, "MoviePlayer"); }
static ClassVerdict gHudCv, gMenuCv, gSnowCv;
static uint32_t gSnowTick;
static SnowFx gGrenMark[8]; static int gGrenMarkN; static uint8_t* gGrenMarkTpl[4]; static int gGrenMarkTplN; static int oPrevEnd = -2;
static bool InGrenGroup(uint8_t* o) { for (int d = 0; d < 5 && o; d++, o = ObjOuter(o)) if (!strcmp(ObjName(o), "GrenadeArcs")) return true; return false; }
static uint8_t* gTplSeen[128]; static uint8_t gTplYes[128]; static int gTplSeenN;
static bool IsGrenMarkTpl(uint8_t* tp) {
  for (int n = 0; n < gGrenMarkTplN; n++) if (gGrenMarkTpl[n] == tp) return true;
  for (int n = 0; n < gTplSeenN; n++) if (gTplSeen[n] == tp) return gTplYes[n] != 0;
  bool yes = false;
  if (InGrenGroup(tp)) { char low[96]; const char* tn = ObjName(tp); int li = 0; for (; tn[li] && li < 95; li++) low[li] = (char)tolower((unsigned char)tn[li]); low[li] = 0;
    yes = false; Log("grenade arc effect %s: kept", ObjPath(tp).c_str()); }
  if (gTplSeenN < 128) { gTplSeen[gTplSeenN] = tp; gTplYes[gTplSeenN++] = yes ? 1 : 0; }
  else if (yes && gGrenMarkTplN < 4) gGrenMarkTpl[gGrenMarkTplN++] = tp;
  return yes;
}
struct PrevProp { int off; char name[48]; }; static PrevProp gPrevProps[24]; static int gPrevPropN;
static uint8_t* gActorSetHidden; static uint8_t* gPrevSeen[32]; static int gPrevSeenN;
static void HideGrenMark(uint8_t* o, uint8_t* tp, int idx);
static void NoteGrenPreview(uint8_t* o) {
  if (oPrevEnd == -2) {
    oPrevEnd = -1;
    for (int i = 0; i < gObjects->num && gPrevPropN < 24; i++) { uint8_t* p = Obj(i); if (!p) continue; uint8_t* pk = ObjClass(p); if (!pk || strcmp(ObjName(pk), "ObjectProperty")) continue;
      uint8_t* ow = ObjOuter(p); if (!ow || !strstr(ObjName(ow), "ArcPreviewComponent")) continue;
      PrevProp& pp = gPrevProps[gPrevPropN]; Rd(p + oPropOff, pp.off); strncpy(pp.name, ObjName(p), 47); pp.name[47] = 0; gPrevPropN++; Log("grenade preview property %s at %d", pp.name, pp.off); }
    gActorSetHidden = FindByPath("Function", "Engine.Actor.SetHidden"); oPrevEnd = 0;
  }
  for (int n = 0; n < gPrevPropN; n++) {
    if (strstr(gPrevProps[n].name, "Trail")) continue;
    uint8_t* v = nullptr; Rd(o + gPrevProps[n].off, v); if (!v || !Alive(v)) continue; uint8_t* vk = ObjClass(v); if (!vk) continue; const char* vn = ObjName(vk);
    bool seen = false; for (int s = 0; s < gPrevSeenN; s++) if (gPrevSeen[s] == v) seen = true;
    if (!seen && gPrevSeenN < 32) { gPrevSeen[gPrevSeenN++] = v; Log("grenade preview %s = %s (%s)", gPrevProps[n].name, ObjName(v), vn); }
    if (strstr(vn, "ParticleSystem") && !strstr(vn, "Component")) { if (!IsGrenMarkTpl(v) && gGrenMarkTplN < 4) gGrenMarkTpl[gGrenMarkTplN++] = v; }
    else if ((strstr(vn, "Particle") || strstr(vn, "Decal") || strstr(vn, "Sprite") || strstr(vn, "StaticMesh")) && v != gWeaponMesh) { int idx = -1; Rd(v + oIndex, idx); HideGrenMark(v, v, idx); }
    else if (gActorSetHidden && strstr(vn, "Emitter")) { int h[1] = { 1 }; CallFn(v, gActorSetHidden, h); }
  }
}
static uint8_t* gPrevComp; static int gPrevCompIdx = -1;
static void HideGrenMark(uint8_t* o, uint8_t* tp, int idx) {
  for (int n = 0; n < gGrenMarkN; n++) if (gGrenMark[n].c == o) return;
  if (gGrenMarkN >= 8) return;
  gGrenMark[gGrenMarkN].c = o; gGrenMark[gGrenMarkN].idx = idx; gGrenMarkN++;
  if (F.setHidden) { int h[1] = { 1 }; CallFn(o, F.setHidden, h); }
  Log("grenade marker %s hidden", ObjName(tp));
}
static bool SnowClassTest(const char* n) { return strstr(n, "ParticleSystemComponent") || strstr(n, "ArcPreviewComponent"); }
static DWORD gSnowScanAt;
static void SnowVisit(uint8_t* o, uint8_t* k, int i) {
  if (strstr(ObjName(k), "ArcPreviewComponent")) { if (strncmp(ObjName(o), "Default__", 9)) { gPrevComp = o; gPrevCompIdx = i; } NoteGrenPreview(o); return; }
  if (!strncmp(ObjName(o), "Default__", 9)) return;
  uint8_t* tp = nullptr; Rd(o + oSnowTpl, tp);
  if (tp && IsGrenMarkTpl(tp)) { HideGrenMark(o, tp, i); return; }
  if (!tp || strncmp(ObjName(tp), "WS_", 3)) return;
  for (int n = 0; n < gSnowN; n++) if (gSnow[n].c == o) return;
  if (gSnowN >= 8) return;
  gSnow[gSnowN].c = o; gSnow[gSnowN].idx = i; gSnowN++;
  if (F.setAbs) { int a[3] = { 1, 1, 0 }; CallFn(o, F.setAbs, a); }
  Log("snow effect %s moved in front of the view", ObjName(tp));
}
static void MoveSnow() {
  if (gSnowDist <= 0.f) { ReleaseSnow(); return; }
  if (oSnowTpl >= 0) { gSnowScanAt = GetTickCount();
    if (!gSnowAbs) { gSnowAbs = true; for (int n = 0; n < gSnowN; n++) if (Obj(gSnow[n].idx) == gSnow[n].c && F.setAbs) { int a[3] = { 1, 1, 0 }; CallFn(gSnow[n].c, F.setAbs, a); } } }
  V3 fw = YawBy({ gSnowDist, 0.f, 0.f }, Y2R(gBaseYaw)); float t[3] = { gBaseLoc.x + fw.x, gBaseLoc.y + fw.y, gBaseLoc.z };
  if (gPrevComp && !(gSnowTick % 3)) { if (Obj(gPrevCompIdx) == gPrevComp) NoteGrenPreview(gPrevComp); else gPrevComp = nullptr; }
  for (int i = 0; i < gGrenMarkN; ) { if (Obj(gGrenMark[i].idx) != gGrenMark[i].c) { gGrenMark[i] = gGrenMark[--gGrenMarkN]; continue; } if (F.setHidden && !(gSnowTick % 3)) { int h[1] = { 1 }; CallFn(gGrenMark[i].c, F.setHidden, h); } i++; }
  for (int i = 0; i < gSnowN; ) { if (Obj(gSnow[i].idx) != gSnow[i].c) { gSnow[i] = gSnow[--gSnowN]; continue; } if (F.setTrans) CallFn(gSnow[i].c, F.setTrans, t); if (gSnowLod >= 0 && gSetLodFn && !(gSnowTick % 30)) { int l[1] = { gSnowLod }; CallFn(gSnow[i].c, gSetLodFn, l); } i++; }
  gSnowTick++;
}
static uint8_t* gSetViewportFn;
static volatile float gHudScale = 0.34f, gHudShiftX = -0.045f, gHudShiftY = 0.02f; static volatile float gHudRigScale = 1.0f, gHudRigShiftX = 0.0f;   static volatile bool gHudInRig; static volatile bool gHudRig; static volatile bool gMusicMove = true; static volatile float gMusicDY = 125.f, gMusicDX = 0.f, gMusicScale = 0.7f, gRigMusicX = 750.f, gRigMusicY = 590.f; static volatile bool gHudFull = true;
struct HudMovie { uint8_t* o; int idx; bool fresh; }; static HudMovie gHud[24]; static int gHudN;
static HudMovie gMenuMov[16]; static int gMenuMovN; static volatile bool gMenuOpen; static int oMovieOpen = -1; static uint32_t mMovieOpen, mCaptureInput; static int oGrappleTarget = -1;
static uint8_t* gEngineObj; static int oSubFont = -1; static uint8_t* gSubFontObj; static float gSubFontOrig; static volatile float gSubScale = 0.4f, gSubScreen = 1.6f;
static void SubtitleFontScale(bool small) {
  static DWORD nextLook; static int tries; if (!gSubFontObj && (int32_t)(GetTickCount() - nextLook) >= 0) { nextLook = GetTickCount() + (tries++ < 6 ? 5000 : 120000);
    for (int i = 0; i < gObjects->num; i++) { uint8_t* o = Obj(i); if (!o) continue; if (strcmp(ObjName(o), "SubtitleMultifont")) continue; uint8_t* k = ObjClass(o); if (!k || !strstr(ObjName(k), "Font")) continue;
      gSubFontObj = o; Rd(o + 0x1a0, gSubFontOrig); Log("subtitle font %s (%s), scale %.2f", ObjName(o), ObjName(k), gSubFontOrig); break; } }
  if (!gSubFontObj || gSubFontOrig <= 0 || !Alive(gSubFontObj)) { if (gSubFontObj && !Alive(gSubFontObj)) gSubFontObj = nullptr; return; }
  float want = gSubFontOrig * (small ? gSubScale : gSubScreen); float now = 0; Rd(gSubFontObj + 0x1a0, now); if (now != want) *(float*)(gSubFontObj + 0x1a0) = want;
}
static uint8_t* gMusicEl; static int gMusicIdx = -1; static uint8_t* gMapEl[2]; static int gMapIdx[2] = { -1, -1 };
static uint8_t *gGfxGetFloat, *gGfxSetFloat; static int oMusicMC = -1, oRigMusicMC = -1, oMapRoot = -1;
static float GfxGet(uint8_t* mc, const wchar_t* m) { struct { const wchar_t* d; int n, mx; float r; int pad[4]; } q{}; q.d = m; q.n = q.mx = (int)wcslen(m) + 1; CallFn(mc, gGfxGetFloat, &q); return q.r; }
static void GfxSet(uint8_t* mc, const wchar_t* m, float f) { struct { const wchar_t* d; int n, mx; float f; int pad[4]; } q{}; q.d = m; q.n = q.mx = (int)wcslen(m) + 1; q.f = f; CallFn(mc, gGfxSetFloat, &q); }
static uint8_t* gGfxGetObject;
static uint8_t* GfxParent(uint8_t* mc) { struct { const wchar_t* d; int n, mx; uint8_t* type; uint8_t* r; int pad[4]; } q{}; q.d = L"_parent"; q.n = q.mx = 8; CallFn(mc, gGfxGetObject, &q); return (q.r && Alive(q.r)) ? q.r : nullptr; }
static void GfxStage(uint8_t* mc, float& x, float& y, int& depth, float& sx) { x = GfxGet(mc, L"_x"); y = GfxGet(mc, L"_y"); depth = 1; sx = 1.f;
  for (uint8_t* c = GfxParent(mc); c && depth < 12; c = GfxParent(c), depth++) { float k = GfxGet(c, L"_xscale") / 100.f; if (k <= 0.f) k = 1.f; x = GfxGet(c, L"_x") + k * x; y = GfxGet(c, L"_y") + k * y; sx *= k; } }
static void PlaceMusicPlayer(bool rig) {
  auto why = [&](const char* r) { static DWORD t; if (GetTickCount() - t > 5000) { t = GetTickCount(); Log("music player not placed (%s): %s", rig ? "Rig" : "foot", r); gHudFull = true; } };
  if (!gGfxGetFloat || !gGfxSetFloat || !gGfxGetObject) return;
  if (!gMusicEl || Obj(gMusicIdx) != gMusicEl) { why("no music element"); return; }
  int s = rig ? 1 : 0; uint8_t* map = gMapEl[s]; if (!map || Obj(gMapIdx[s]) != map) { why("no radar element"); return; }
  uint8_t* mroot = nullptr; uint8_t* minner = nullptr; uint8_t* mus = nullptr; Rd(map + oMapRoot, mroot); Rd(map + oMapRoot - 4, minner); Rd(gMusicEl + (rig ? oRigMusicMC : oMusicMC), mus);
  if ((!mroot || !Alive(mroot)) && minner && Alive(minner)) mroot = minner;
  if (!mroot || !Alive(mroot)) { why("no radar clip"); return; }
  if (!mus || !Alive(mus)) { why("no music clip"); return; }
  float rx, ry, ux, uy, rs, us; int rd, ud; GfxStage(mroot, rx, ry, rd, rs); GfxStage(mus, ux, uy, ud, us);
  float ih = (minner && Alive(minner)) ? GfxGet(minner, L"_height") : -1.f, iw = (minner && Alive(minner)) ? GfxGet(minner, L"_width") : -1.f;
  float lx = GfxGet(mus, L"_x"), ly = GfxGet(mus, L"_y"), uv = GfxGet(mus, L"_visible");
  static DWORD tl; if (GetTickCount() - tl > 10000) { tl = GetTickCount(); Log("hud %s: radar on stage %.0f %.0f (depth %d, scale %.2f), inner map %.0f x %.0f | music on stage %.0f %.0f (depth %d, scale %.2f), own %.0f %.0f, visible %.0f", rig ? "Rig" : "foot", rx, ry, rd, rs, iw, ih, ux, uy, ud, us, lx, ly, uv); }
  if (gMusicMove && rig) {
    { float want = 100.f * gMusicScale; if (fabsf(GfxGet(mus, L"_xscale") - want) > 0.5f) { GfxSet(mus, L"_xscale", want); GfxSet(mus, L"_yscale", want); } }
    float uw = GfxGet(mus, L"_width") * us; float wantSX = rx - uw * 0.5f + gMusicDX, wantSY = ry + gMusicDY;
    if (rig) { wantSX = gRigMusicX - uw * 0.5f; wantSY = gRigMusicY; }
    float nx = lx + (wantSX - ux) / us, ny = ly + (wantSY - uy) / us;
    if (fabsf(nx - lx) > 0.5f) GfxSet(mus, L"_x", nx); if (fabsf(ny - ly) > 0.5f) GfxSet(mus, L"_y", ny);
  }
}
static void PlaceHud(bool small) {
  if (!gSetViewportFn || !gBigSide || !gBigW) return;
  static int cursor, fast; int count = gObjects->num; if (gHudFull) { gHudFull = false; cursor = 0; fast = count; memset(&gHudCv, 0, sizeof gHudCv); memset(&gMenuCv, 0, sizeof gMenuCv); memset(&gSnowCv, 0, sizeof gSnowCv); }
  if (gSnowFull) { gSnowFull = false; fast = count; }
  int steps = fast > 0 ? 20000 : 1000; fast -= steps;
  bool snowOn = GetTickCount() - gSnowScanAt < 100;
  for (int s = 0; s < steps; s++) {
    if (cursor >= count) cursor = 0; int i = cursor++;
    uint8_t* o = ObjQ(i); if (!o) continue; uint8_t* k = ClassQ(o); if (!k) continue;
    if (snowOn && ClassMatters(gSnowCv, k, SnowClassTest)) { SnowVisit(o, k, i); continue; }
    if (!ClassMatters(gHudCv, k, HudClassTest)) continue; const char* cn = ObjName(k);
    if (strstr(cn, "LPGFxUIElementMusicPlayer") || (strstr(cn, "LPGFxUIElementMinimap") && !strstr(cn, "Future"))) {
      uint8_t* mp = nullptr; Rd(o + 0x38, mp); if (!mp || !Alive(mp) || !strncmp(ObjName(o), "Default__", 9)) continue;
      if (strstr(cn, "MusicPlayer")) { if (gMusicEl != o) { gMusicEl = o; gMusicIdx = i; static int lg; if (lg++ < 6) Log("music player element %s", ObjName(o)); } }
      else { int s = strstr(cn, "VS") ? 1 : 0; if (gMapEl[s] != o) { gMapEl[s] = o; gMapIdx[s] = i; static int lg; if (lg++ < 6) Log("radar element %s (%s)", ObjName(o), cn); } }
      continue; }
    if (!strstr(cn, "MoviePlayer")) continue;
    if (strstr(cn, "Shop") || strstr(cn, "JobLog") || strstr(cn, "Munitions") || strstr(cn, "Metagame") || strstr(cn, "WristPDA")) {
      bool k2 = false; for (int n = 0; n < gMenuMovN; n++) if (gMenuMov[n].o == o) k2 = true;
      if (!k2 && gMenuMovN < 16 && strncmp(ObjName(o), "Default__", 9)) { gMenuMov[gMenuMovN++] = { o, i, false }; Log("menu movie %s (%s)", ObjName(o), cn); }
      continue;
    }
    if (!(strstr(cn, "HUD") || strstr(cn, "GameMessage")) || strstr(cn, "VSHUD")) continue;
    if (!strncmp(ObjName(o), "Default__", 9)) continue;
    static const char* const skip[] = { "FrontEnd", "Pause", "Credits", "JobLog", "Munitions", "Metagame", "WristPDA", "MessageBox", "CheatMap", "Scoreboard", "FriendsList", "ViewManager" };
    bool no = false; for (const char* x : skip) if (strstr(cn, x)) no = true; if (no) continue;
    bool known = false; for (int n = 0; n < gHudN; n++) if (gHud[n].o == o) known = true;
    if (known || gHudN >= 24) continue;
    gHud[gHudN++] = { o, i, true }; Log("display movie %s (%s)", ObjName(o), cn);
  }
  { bool open = false; for (int n = 0; n < gMenuMovN; ) { if (Obj(gMenuMov[n].idx) != gMenuMov[n].o) { gMenuMov[n] = gMenuMov[--gMenuMovN]; continue; } uint32_t f = 0; if (oMovieOpen >= 0 && mMovieOpen && Rd(gMenuMov[n].o + oMovieOpen, f) && (f & mMovieOpen)) {
        uint8_t* mc = ObjClass(gMenuMov[n].o); bool pda = mc && strstr(ObjName(mc), "WristPDA");
        if (!pda || (mCaptureInput && (f & mCaptureInput))) open = true; }
      n++; }
    { static DWORD walkSince; bool walking = S && (fabsf(S->stick[0][0]) > 0.5f || fabsf(S->stick[0][1]) > 0.5f); if (!walking) walkSince = 0; else if (!walkSince) walkSince = GetTickCount(); else if (open && GetTickCount() - walkSince > 1000) { static int lg; if (lg++ < 5) Log("menu reported open while walking: back to 3D"); open = false; } }
    if (open != gMenuOpen) Log("menu over play %s", open ? "open: floating screen" : "closed"); gMenuOpen = open; }
  SubtitleFontScale(small);
  { static uint32_t mt; if (small && !(mt++ % 30)) PlaceMusicPlayer(gHudInRig); }
  static bool was = false, wasRig = false; static uint32_t tick; bool force = small != was || gHudRig != wasRig || !(tick++ % 72); was = small; wasRig = gHudRig;
  bool tagging = false;
  if (small && !gHudRig && gLastPawn && oWeap >= 0) { static uint8_t* fTagAct; static int oTagTgt = -2; if (oTagTgt == -2) { fTagAct = FindByPath("Function", "LostPlanetGame.LPWeaponPistol.IsDNATaggerActive"); oTagTgt = PropOff("ObjectProperty", "LostPlanetGame.LPWeaponPistol.CurrentTaggedTarget"); Log("DNA tagger: function %p, target field %d", fTagAct, oTagTgt); }
    uint8_t* wp = nullptr; Rd(gLastPawn + oWeap, wp);
    if (wp && Alive(wp) && ObjClass(wp) && strstr(ObjName(ObjClass(wp)), "Pistol")) { uint8_t* tg = nullptr; if (oTagTgt >= 0) Rd(wp + oTagTgt, tg); struct { uint32_t r; int pad[3]; } q{}; if (fTagAct) CallFn(wp, fTagAct, &q); tagging = tg || (q.r & 1); } }
  gTagging = tagging;
  { static bool wasTag; if (tagging != wasTag) { wasTag = tagging; force = true; Log("DNA tagger %s: displays %s", tagging ? "in use" : "put away", tagging ? "full size" : "small again"); } }
  float sc = small ? (gHudRig ? gHudRigScale : (tagging ? 1.f : gHudScale)) : 1.f; bool shift = small && !gHudRig && !tagging;
  int h = (int)(gBigSide * sc), w = (int)(gBigW * sc);
  int r[4] = { (gBigW - w) / 2 + (shift ? (int)(gBigW * gHudShiftX) : (small && gHudInRig ? (int)(gBigW * gHudRigShiftX) : 0)), (gBigSide - h) / 2 + (shift ? (int)(gBigSide * gHudShiftY) : 0), w, h };
  {
    bool scoped = small && !gHudRig && !tagging && S && S->ammoMag >= 0 && S->trigger[0] > 0.5f;
    static bool wasScoped; if (scoped != wasScoped) { wasScoped = scoped; force = true; static int lg; if (lg++ < 6) Log("scope %s: displays %s", scoped ? "up" : "down", scoped ? "hidden" : "back"); }
    if (scoped) { r[0] = 0; r[1] = 0; r[2] = 1; r[3] = 1; } }
  for (int n = 0; n < gHudN; ) {
    if (Obj(gHud[n].idx) != gHud[n].o) { gHud[n] = gHud[--gHudN]; continue; }
    if (force || gHud[n].fresh) { CallFn(gHud[n].o, gSetViewportFn, r); gHud[n].fresh = false; }
    n++;
  }
}
static void NoteNearThings(uint8_t* pawn) {
  static int cursor; static std::vector<uint8_t*> seen; int count = gObjects->num;
  for (int s = 0; s < 3000; s++) {
    if (cursor >= count) cursor = 0; int i = cursor++;
    uint8_t* o = Obj(i); if (!o || oL2W < 0 || oCompOwner < 0) continue; uint8_t* k = ObjClass(o); if (!k) continue; const char* cn = ObjName(k);
    if (!(strstr(cn, "MeshComponent") || strstr(cn, "ParticleSystemComponent") || strstr(cn, "LightComponent") || strstr(cn, "LensFlare") || strstr(cn, "Sprite")) || !strncmp(ObjName(o), "Default__", 9)) continue;
    uint8_t* own = nullptr; Rd(o + oCompOwner, own); if (!own || own == pawn) continue;
    float m[16]; if (!Rd(o + oL2W, m)) continue; V3 d{ m[12] - gBaseLoc.x, m[13] - gBaseLoc.y, m[14] - gBaseLoc.z }; float dist = sqrtf(Dot(d, d)); if (dist > 120.f) continue;
    if (std::find(seen.begin(), seen.end(), o) != seen.end()) continue; if (seen.size() > 200) seen.clear(); seen.push_back(o);
    uint8_t* as = nullptr; int ao = strstr(cn, "Skeletal") ? oSkelAsset : (strstr(cn, "StaticMesh") ? oStatAsset : (strstr(cn, "Particle") ? oSnowTpl : -1)); if (ao >= 0) Rd(o + ao, as);
    uint8_t* oc = ObjClass(own); Log("near the player (%.0f cm): %s %s of %s", dist, cn, as ? ObjName(as) : "-", oc ? ObjName(oc) : "-");
  }
}
static void ListEffects() {
  int shown = 0;
  for (int i = 0; i < gObjects->num && shown < 40; i++) {
    uint8_t* o = Obj(i); if (!o) continue; uint8_t* k = ObjClass(o); if (!k || !ClassMatters(gSnowCv, k, [](const char* n) { return strstr(n, "ParticleSystemComponent") != nullptr; }) || !strncmp(ObjName(o), "Default__", 9)) continue;
    uint8_t* tp = nullptr; Rd(o + oSnowTpl, tp); if (!tp || oL2W < 0) continue;
    float m[16]; if (!Rd(o + oL2W, m)) continue; V3 d{ m[12] - gBaseLoc.x, m[13] - gBaseLoc.y, m[14] - gBaseLoc.z }; float dist = sqrtf(Dot(d, d));
    if (dist > 1500.f) continue;
    Log("effect %s, %.0f cm away", ObjName(tp), dist); shown++;
  }
  Log("effects near the player: %d", shown);
}
static void NoteMove(void* self, bool started) {
  uint8_t* owner = nullptr; if (oMoveOwner < 0 || !Rd((uint8_t*)self + oMoveOwner, owner) || !owner || owner != gLastPawn) return;
  uint8_t* cl = ObjClass((uint8_t*)self); if (!cl) return; const char* n = ObjName(cl);
  { static int lg; static const char* lastN; static bool lastS; static DWORD lastT; bool dup = n == lastN && started == lastS && GetTickCount() - lastT < 50; lastN = n; lastS = started; lastT = GetTickCount(); if (!dup && lg++ < 3000) { int mag = -1;   uint8_t* w = nullptr; if (oWeap >= 0) Rd(owner + oWeap, w); if (w && oAmmoMag >= 0) Rd(w + oAmmoMag, mag);
      Log("special move %s %s | magazine %d, right trigger %.2f, weapon %s", n, started ? "started" : "ended", mag, S ? S->trigger[1] : -1.f, w ? ObjName(ObjClass(w)) : "none"); } }
  if (started && !(gLedgeMove && strstr(n, "KismetAnim"))) { bool ledge = strstr(n, "LedgeCov") != nullptr; if (ledge != gLedgeMove) Log("ledge: %s", ledge ? "on the wall, outside view" : "off the wall"); gLedgeMove = ledge; if (ledge) gLedgeAt = GetTickCount(); }
  if (started && strstr(n, "Grenade")) gSnowFull = true;
  if (started && strstr(n, "Cov")) gCoverLog = 40;
  { bool skip = strstr(n, "WinchFire") || strstr(n, "Shield") || strstr(n, "Reload") || strstr(n, "JobLog") || strstr(n, "EnterVS") || strstr(n, "ExitVS") || strstr(n, "Cov") || strstr(n, "Grenade") || strstr(n, "Repair") || strstr(n, "HitReaction") || strstr(n, "ThermalPost");
    if (started && !skip) { gQteMove = true; gQteName = n; } else if (!started && n == gQteName) { gQteMove = false; gQteName = nullptr; } }
  if (started && gSceneRaw && !gScenePlay && (strstr(n, "PlayerVSDrill") || strstr(n, "ForkArmGrab") || strstr(n, "WinchArmFire") || strstr(n, "WeaponReload") || strstr(n, "VSShield"))) { gScenePlay = true; gCinHold = false; Log("scene: the player plays (%s), back to 3D", n); }
  if (strstr(n, "ForkArmGrab_Kill")) gKillAt = GetTickCount() | 1;
  if (strstr(n, "IssStruggle")) { if (started != gHeadFollowMove) Log("soldier fight: %s", started ? "floating screen, knife aim always on the weak point" : "over"); gHeadFollowMove = started; }
  if (strstr(n, "Winched")) { if (started != gWinchedMove) Log("winch: %s", started ? "on an enemy, left stick click = taser" : "off"); gWinchedMove = started; }
  if (strstr(n, "ThermalPost")) { if (started != gThermalMove) Log("thermal post: %s", started ? "floating screen" : "done"); gThermalMove = started; }
  else if (strstr(n, "Repair")) gRepairMove = started;
  else if (strstr(n, "ShackBridge")) gRepairMove = gMashMove = started;
  else if (strstr(n, "Leech")) gRepairMove = gStruggleMove = started;
  else if (strstr(n, "EnterVS")) gEnterRigMove = started;
  else if (strstr(n, "Struggle")) gStruggleMove = started;
  else if (strstr(n, "VSIP") || strstr(n, "ForkArm") || strstr(n, "Winch")) { gRigToolMove = started; if (strstr(n, "Twist")) gTwistMove = started; }
  else if (strstr(n, "KismetAnim") || strstr(n, "PickUp") || strstr(n, "InteractionObject")) { gAnimMove = started; gAnimViewBack = started && strstr(n, "KismetAnim"); }
}

static void ShakeOff(uint8_t* pc, bool off) {
  static int oPCam = -2, oShk = -1, oDis = -1; static uint32_t mask;
  if (oPCam == -2) { oPCam = PropOff("ObjectProperty", "Engine.PlayerController.PlayerCamera"); oShk = PropOff("ObjectProperty", "Engine.Camera.CameraShakeCamMod"); oDis = PropOff("BoolProperty", "Engine.CameraModifier.bDisabled");
    if (uint8_t* bp = FindByPath("BoolProperty", "Engine.CameraModifier.bDisabled")) for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(bp + k, v); if (v && !(v & (v - 1))) { mask = v; break; } }
    Log("camera shake: camera %d, shake part %d, off flag %d mask 0x%x", oPCam, oShk, oDis, mask); }
  if (oPCam < 0 || oShk < 0 || oDis < 0 || !mask || !pc) return;
  uint8_t* cam = nullptr; Rd(pc + oPCam, cam); if (!cam || !Alive(cam)) return; uint8_t* mod = nullptr; Rd(cam + oShk, mod); if (!mod || !Alive(mod)) return;
  uint32_t* f = (uint32_t*)(mod + oDis); bool now = (*f & mask) != 0; if (now == off) return;
  if (off) *f |= mask; else *f &= ~mask; static int lg; if (lg++ < 6) Log("camera shake %s", off ? "off (head view)" : "on again (floating screen)"); }
static void OnViewPoint(uint8_t* pc, uint8_t* parms) {
  gViewCalls++; gLastPC = pc; gGameTid = GetCurrentThreadId();
  if (gGameReady) RunGameCommands(pc);
  bool firstInFrame = !gViewSincePush;
  gViewSincePush = true;
  if (!gGameReady || !HostLive()) { gWantMode = MODE_SCREEN; return; }
  uint8_t* pawn = nullptr; Rd(pc + oPawn, pawn); gHavePawn = pawn != nullptr;
  if (!pawn || (gPauseObj && Obj(gPauseObjIdx) != gPauseObj)) gPauseMenuUp = false;
  uint32_t bits = 0; if (oCin >= 0) Rd(pc + oCin, bits);
  uint8_t* wi = nullptr, *pauser = nullptr; if (oWI >= 0) Rd(pc + oWI, wi); if (wi && oPauser >= 0) Rd(wi + oPauser, pauser);
  if (firstInFrame && S) {
    static int prevYaw, spinCount; int yawNow = *(int*)(parms + 0x10); int dy = (short)(yawNow - prevYaw); prevYaw = yawNow;
    bool idle = fabsf(S->stick[1][0]) < 0.12f;
    if (!pawn || !(strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn") || gEnterRigMove) || gStruggleMove || gRigToolMove) idle = false;
    if (!gEnterRigMove && gRigChangeAt && GetTickCount() - gRigChangeAt > 4000) idle = false;
    { static DWORD tY; if ((int32_t)(GetTickCount() - gYawLogUntil) < 0 && GetTickCount() - tY > 250 && Exists(L"lp3vr-test.enable")) { tY = GetTickCount(); Log("yaw after change: %d, step %d, stick %.2f, on %s, outside %d", yawNow, dy, S->stick[1][0], pawn ? ObjName(ObjClass(pawn)) : "none", (int32_t)(GetTickCount() - gOutsideUntil) < 0); } }
    if (idle && abs(dy) > 1000 && pawn) spinCount = 100;
    if (idle && abs(dy) > 90) { if (++spinCount > 12) { if ((int32_t)(GetTickCount() - gOutsideUntil) > 0) Log("outside view: the view turns without the stick"); { DWORD nowO = GetTickCount(); static DWORD lastEnd; bool soon = nowO - lastEnd < 1000; DWORD want = nowO + (soon ? 1500 : 700); if ((int32_t)(want - gOutsideUntil) > 0) gOutsideUntil = want; lastEnd = gOutsideUntil; } } } else spinCount = 0;
    static int wasRig = -1; int isRig = pawn && strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn") ? 1 : 0;
    if (S && pawn) S->inRig = (uint32_t)isRig;
    if (pawn && isRig != wasRig) {
      gRigChangeAt = GetTickCount();
      if (wasRig >= 0) { DWORD want = GetTickCount() + (DWORD)(isRig ? gOutsideIn : gOutsideOut); if ((int32_t)(want - gOutsideUntil) > 0) gOutsideUntil = want; gYawLogUntil = GetTickCount() + 8000; Log("outside view: %s the Rig", isRig ? "entering" : "leaving"); }
      wasRig = isRig;
    }
  }
  if (pawn != gLastPawn) { static uint8_t *pendPawn, *pendBody, *pendWeap, *pendCls; uint8_t* ob = gRigMesh ? gRigMesh : gRigTry;
    if (gLastPawn && Alive(gLastPawn) && (ob || gWeaponMesh)) { pendPawn = gLastPawn; pendBody = ob; pendWeap = gWeaponMesh; pendCls = ObjClass(gLastPawn); }
    if (pawn && pendPawn && pawn != pendPawn && Alive(pendPawn) && ObjClass(pawn) == pendCls) { int h[1] = { 1 };
      if (pendBody && Alive(pendBody)) { BoneVisibility(pendBody, false); if (F.setHidden) CallFn(pendBody, F.setHidden, h); if (F.setNoSee) CallFn(pendBody, F.setNoSee, h); }
      if (pendWeap && Alive(pendWeap) && F.setHidden) CallFn(pendWeap, F.setHidden, h);
      Log("character replaced: body and weapon of the old one hidden again"); }
    if (pawn) pendPawn = pendBody = pendWeap = pendCls = nullptr; }
  if (pawn != gLastPawn) { if (pawn && !gLastPawn && S) { S->recenterReq++; Log("level start: recentre"); gLevelStartAt = GetTickCount(); gLoadPauseArmed = true; gLoadPauseSeen = false; gQteMove = false; gQteName = nullptr; if (gCinHold) { gCinHold = false; Log("cutscene: hold from before the level start dropped"); } gAaAt = GetTickCount() + 1000; gAaLeft = 3; gPpFx.clear(); gPpCursor = 0; } gLastPawn = pawn; gHiddenN = 0; gLoggedComps = false; gHideTick = 0; gWeaponMesh = nullptr; gRigOn = false; gRigMesh = nullptr; gRigTry = nullptr; gFastTravelZone = false; gSnowFull = true; gHeadFollowMove = gThermalMove = gWinchedMove = gLedgeMove = gMashMove = gRepairMove = gStruggleMove = gEnterRigMove = gAnimMove = gRigToolMove = gTwistMove = false; gAimPawn = nullptr; gHeadOff = -1.f; gHeadMeasureFor = nullptr; gHudFull = true; }
  {
    uint8_t* vtNow = nullptr; if (oVT >= 0) Rd(pc + oVT, vtNow);
    bool scene = (bits & cinMask) || (vtNow && vtNow != pawn); gSceneRaw = scene; if (!scene || (vtNow && vtNow != pawn)) gScenePlay = false; { static DWORD flagOnly; static bool afterKill; bool fo = scene && !gScenePlay && !(vtNow && vtNow != pawn) && pawn;
      if (!fo) { flagOnly = 0; afterKill = false; } else if (!flagOnly) { flagOnly = GetTickCount(); afterKill = gKillAt && flagOnly - gKillAt < 45000; }
      gSceneHint = fo && afterKill && GetTickCount() - flagOnly > 2500; } if (gScenePlay) scene = false; bool outside = (int32_t)(GetTickCount() - gOutsideUntil) < 0;
    bool wasStereoView = gWantMode == MODE_STEREO;
    if (gLedgeMove && pawn && oWeap >= 0 && GetTickCount() - gLedgeAt > 1000) { uint8_t* lw = nullptr; Rd(pawn + oWeap, lw); if ((lw && ObjClass(lw) && !strstr(ObjName(ObjClass(lw)), "WeaponNone")) || GetTickCount() - gLedgeAt > 120000) { gLedgeMove = false; Log("ledge: weapon back in hand, head view again"); } }
    if (gDirectorCam && GetTickCount() - gDirectorAt > 120000) { gDirectorCam = false; Log("guided camera: still on after 2 minutes, back to 3D"); }
    static bool cinArmed = true; if (!(bits & cinMask)) cinArmed = true;
    static bool cinAtStart; if (!gCinHold) cinAtStart = false;
    if (scene && (bits & cinMask)) { if (!gCinHold && cinArmed) { Log("cutscene: floating screen until the game ends its film camera"); gCinHold = true; cinArmed = false; cinAtStart = gLevelStartAt && GetTickCount() - gLevelStartAt < 3000; } if (gCinHold) gCinSceneAt = GetTickCount(); }
    else if (gCinHold && cinAtStart) { gCinHold = false; Log("cutscene: level entry flag gone, back to 3D at once"); }
    else if (gCinHold && GetTickCount() - gCinSceneAt > 5000) { gCinHold = false; Log("cutscene: film camera not ended after 5 s, back to 3D"); }
    if (gLoadPauseArmed && pawn) { DWORD since = GetTickCount() - gLevelStartAt; if (pauser) gLoadPauseSeen = true; else if (gLoadPauseSeen || since > 5000) gLoadPauseArmed = false; if (since > 30000) gLoadPauseArmed = false; }
    static DWORD slowAt; { static DWORD prevV; DWORD nv = GetTickCount(); if (firstInFrame) { if (prevV && nv - prevV > 80) slowAt = nv; prevV = nv; } }
    bool loadPause = gLoadPauseArmed && pauser && pawn && !gPauseMenuUp && !gMenuOpen && (!slowAt || GetTickCount() - slowAt > 1500);
    bool st = pawn && (!pauser || loadPause) && !gForceScreen && !gRepairMove && !gThermalMove && !gLedgeMove && !gDirectorCam && !gCinHold && !gEnterRigMove && !gMenuOpen && !gHeadFollowMove && (gStruggleMove || (!scene && !outside));
    { static int lastSt = -1; if ((int)st != lastSt) { lastSt = (int)st; Log("view %s: pawn %d pause %d (load pause %d, pause menu %d) menu %d scene %d outside %d cutscene hold %d Rig move %d repair %d thermal %d ledge %d guided %d forced %d", st ? "3D" : "screen", pawn ? 1 : 0, pauser ? 1 : 0, (int)loadPause, (int)gPauseMenuUp, (int)gMenuOpen, (int)scene, (int)outside, (int)gCinHold, (int)gEnterRigMove, (int)gRepairMove, (int)gThermalMove, (int)gLedgeMove, (int)gDirectorCam, (int)gForceScreen); } }
    gNoPointer = pawn && (!pauser || loadPause) && !gMenuOpen && !(bits & cinMask);
    if (pawn && !pauser && firstInFrame && oPlayerInput >= 0 && oUsingPad >= 0 && mUsingPad) { uint8_t* in = nullptr; Rd(pc + oPlayerInput, in); uint32_t v = 0; if (in && Rd(in + oUsingPad, v) && !(v & mUsingPad)) { static int lg; if (lg++ < 5) Log("button pictures back to the pad"); *(uint32_t*)(in + oUsingPad) = v | mUsingPad; if (gSetPadFn) { int a[4] = { 1, 0, 0, 0 }; CallFn(in, gSetPadFn, a); } } }
    if (st && !wasStereoView && gGameReady && gAaLeft < 2) { gAaAt = GetTickCount() + 1500; gAaLeft = 2; }
    if (firstInFrame && oIgnoreLook >= 0) {
      uint8_t lk = 0; Rd(pc + oIgnoreLook, lk); static uint8_t lastLk; static DWORD lockedSince;
      if (lk != lastLk) { Log("look lock %d -> %d (scene %d)", lastLk, lk, (int)scene); lastLk = lk; }
      bool pushing = S && fabsf(S->stick[1][0]) > 0.5f;
      if (st && !scene && !gStruggleMove && lk && pushing) { if (!lockedSince) lockedSince = GetTickCount(); else if (GetTickCount() - lockedSince > 3000) { *(pc + oIgnoreLook) = 0; lastLk = 0; lockedSince = 0; Log("look lock left over after a scene: cleared"); } }
      else lockedSince = 0;
    }
    gWantMode = st ? MODE_STEREO : MODE_SCREEN;
    if (firstInFrame && S) {
      bool rigP = pawn && strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn");
      if (pawn && !pauser && gOptView) gOptView = 0;
      gInPause = pawn && pauser && !(gWantMode == MODE_STEREO); if (!gInPause) gPauseMenuUp = false;
      bool snapOn = gSnapDeg > 0 && st && !rigP && !gStruggleMove && !gRepairMove;
      gSnapActive = snapOn;
      static bool armed = true; static int phase, startYaw, wantU, prevYaw; static DWORD t0, t2; int yawView = *(int*)(parms + 0x10); DWORD nowS = GetTickCount();
      if (phase == 3) { int turned = (short)(yawView - startYaw);
        if (abs(turned) >= abs(wantU) / 2) { phase = 0; S->snapHoldUntil = nowS + 25; static int lg3; if (lg3++ < 8) Log("snap turn: camera turned %d of %d at once (%lu ms)", turned, wantU, nowS - t0); }
        else if (nowS - t0 > 60) { gSnapDirectFailed = true; Log("snap turn: the camera's turn did not move the view (%d of %d), back to the stick push", turned, wantU); phase = 1; t0 = nowS; startYaw = yawView; gSnapPulseDir = wantU > 0 ? 1.f : -1.f; gSnapPulseUntil = nowS + 400; S->snapHoldUntil = nowS + 120; }
        else S->snapHoldUntil = nowS + 60; }
      else if (phase == 1) { int turned = (short)(yawView - startYaw);
        if (abs(turned) >= abs(wantU) * 17 / 20 || nowS - t0 > 350) { gSnapPulseUntil = nowS; phase = 2; t2 = nowS; static int lg; if (lg++ < 8) Log("snap turn: %d of %d in %lu ms (camera input x%.0f)", turned, wantU, nowS - t0, (double)gSnapBoost); S->snapHoldUntil = nowS + 12; }
        else S->snapHoldUntil = nowS + 120; }
      else if (phase == 2) { int step = abs((short)(yawView - prevYaw));
        if (step < 40 || nowS - t2 > 200) { phase = 0; static int lg2; if (lg2++ < 8) Log("snap turn: settled at %d of %d after %lu ms", (int)(short)(yawView - startYaw), wantU, nowS - t0); }
      }
      prevYaw = yawView;
      float rxS = S->stick[1][0];
      if (fabsf(rxS) < 0.35f) armed = true;
      if (snapOn && armed && !phase && fabsf(rxS) > 0.7f) { armed = false; wantU = (int)gSnapDeg * 65536 / 360 * (rxS > 0 ? 1 : -1);
        startYaw = yawView; t0 = nowS;
        uint8_t *cam = nullptr, *ct = nullptr, *cm = nullptr; if (!gSnapDirectFailed && oPCam >= 0 && oCamType >= 0 && oCamMode >= 0 && oRotFromInput >= 0) { Rd(pc + oPCam, cam); if (cam) Rd(cam + oCamType, ct); if (ct) Rd(ct + oCamMode, cm); }
        const char* cmn = (cm && Readable(cm, 0x100)) ? ObjName(ObjClass(cm)) : "";
        if (strstr(cmn, "AimControl")) { int* rr = (int*)(cm + oRotFromInput); static int lg4; if (lg4++ < 4) Log("snap turn: camera mode %s, its turn %d %d %d", cmn, rr[0], rr[1], rr[2]); rr[1] += wantU; phase = 3; S->snapHoldUntil = nowS + 60; }
        else { static int lg5; if (lg5++ < 4 && !gSnapDirectFailed) Log("snap turn: camera mode %s has no turn of its own", cmn[0] ? cmn : "none"); gSnapPulseDir = rxS > 0 ? 1.f : -1.f; gSnapPulseUntil = nowS + 400; S->snapHoldUntil = nowS + 120; phase = 1; }
        S->snapCount++; }
      if (!snapOn && phase) { phase = 0; gSnapPulseUntil = nowS; }
    }
    if (firstInFrame) { uint8_t* gt = nullptr; if (oGrappleTarget >= 0) Rd(pc + oGrappleTarget, gt);
      gHudInRig = pawn && strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn"); gHudRig = gHudInRig || gt;
      { ModClock mh(gModHud); PlaceHud(st); } } }
  bool stereo = gWantMode == MODE_STEREO;
  gCur.stereo = 0;
  { static uint8_t* lastVT = (uint8_t*)1; uint8_t* vt = nullptr; if (oVT >= 0) Rd(pc + oVT, vt); if (vt != lastVT) { lastVT = vt; Log("view target %s, pawn %p, same=%d", vt ? ObjName(vt) : "none", pawn, vt == pawn); } }
  gMenuShown = !pawn || pauser; gScenePointer = pawn && !pauser && !gMenuOpen;
  if (!stereo) {
    if (F.hideCross && oHUD >= 0 && pawn && !pauser && !gMenuOpen && firstInFrame) { uint8_t* hud = nullptr; Rd(pc + oHUD, hud);
      if (hud && ObjClass(hud) && strstr(ObjName(ObjClass(hud)), "LPHUD")) { static bool shownForRepair;
        if (gRepairMove && !gMashMove && !gStruggleMove) { if (!shownForRepair) { shownForRepair = true; int a[2] = { 0, 0 }; CallFn(hud, F.hideCross, a); Log("repair: game crosshair shown for the repair bar"); } }
        else { shownForRepair = false; int a[2] = { 1, 0 }; CallFn(hud, F.hideCross, a); } gXhReapply = true; } }
    ShakeOff(pc, false);
    ShowHead();
    if (gSnowAbs) ReleaseSnow();
    ReleaseRig();
    ShowBody();
    { static uint8_t* lastMesh; static DWORD tU; uint8_t* m = nullptr; if (pawn && oMesh >= 0) Rd(pawn + oMesh, m);
      if (m && Alive(m) && (m != lastMesh || GetTickCount() - tU > 1000)) { if (m != lastMesh) Log("outside view: head bones shown on the current character mesh %p", m); lastMesh = m; tU = GetTickCount();
        BoneVisibility(m, false); if (F.unhideBone && gHeadName) { struct { int n[2]; int opt; int pad[3]; } q{}; q.n[0] = gHeadName; CallFn(m, F.unhideBone, &q); } } }
    ReleaseWeapon();
    return;
  }

  ShakeOff(pc, true);
  VrPose eye, raw, aim, grip; VrFov fov; uint32_t valid = 0;
  { static VrPose cEye, cRaw, cAim, cGrip; static VrFov cFov; static uint32_t cValid; static bool have;
    if (firstInFrame || !have || !gLatchPose) { if (!ReadPoseBlock(eye, gCurEye, raw, fov, aim, grip, valid)) return; cEye = eye; cRaw = raw; cFov = fov; cAim = aim; cGrip = grip; cValid = valid; have = true; }
    else { eye = cEye; raw = cRaw; fov = cFov; aim = cAim; grip = cGrip; valid = cValid; } }
  ComputeFov();

  float* outLoc = (float*)parms; int* outRot = (int*)(parms + 0xc);
  gBaseYaw = outRot[1];
  if ((gStruggleMove || gAnimMove) && oRotation >= 0 && !strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn")) { int rotNow[3] = {}; if (Rd(pawn + oRotation, rotNow)) gBaseYaw = rotNow[1]; }

  int isFP = 0; if (F.firstPerson && oCam >= 0) { uint8_t* cam = nullptr; Rd(pc + oCam, cam); if (cam) { int ret[4] = {}; CallFn(cam, F.firstPerson, ret); isFP = ret[0]; } }
  V3 base;
  { static int rawWas = -1; if (isFP != rawWas) { rawWas = isFP; if (Exists(L"lp3vr-test.enable")) Log("view: game reports first person %d on %s", isFP, ObjName(ObjClass(pawn))); } }
  if (isFP && !strstr(ObjName(ObjClass(pawn)), "VSPlayerPawn")) isFP = 0;
  if (F.hideCross && oHUD >= 0 && !gStruggleMove) {
    static int wasFP = -1; static uint32_t tick; uint8_t* hud = nullptr; Rd(pc + oHUD, hud); if (gXhReapply) { gXhReapply = false; wasFP = -1; }
    if (hud && ObjClass(hud) && strstr(ObjName(ObjClass(hud)), "LPHUD")) {
      if (isFP != wasFP || !(tick++ % 8)) { if (!isFP || isFP != wasFP) { int a[2] = { isFP ? 0 : 1, 0 }; CallFn(hud, F.hideCross, a); } }
      if (isFP != wasFP) Log("crosshair: game crosshair %s", isFP ? "allowed in the game's first person view" : "kept off on foot");
      wasFP = isFP;
    }
  }
  if (isFP) { V3 fw = YawBy({ gRigForward, 0.f, 0.f }, Y2R(gBaseYaw)); base = { outLoc[0] + fw.x, outLoc[1] + fw.y, outLoc[2] + gRigUp }; if (S) S->ammoMag = -1;
    if (firstInFrame) { float gp = (short)(outRot[0] & 0xffff) * (360.f / 65536.f); VrPose hr = S->headRel; float hp = Rot(PoseRot(hr, gBaseYaw)).p * (360.f / 65536.f);
      gRigPitchErr = hp - gp; gRigHeadPitch = hp; gRigPitchOn = true; gRigPitchAt = GetTickCount(); } }
  else {
    if (firstInFrame) { float gp = (short)(outRot[0] & 0xffff) * (360.f / 65536.f); VrPose hr = S->headRel; float hp = Rot(PoseRot(hr, gBaseYaw)).p * (360.f / 65536.f); gRigPitchErr = hp - gp; gRigHeadPitch = hp; gRigPitchOn = true; gRigPitchAt = GetTickCount(); }
    float loc[3] = {}, eyeH = 0; Rd(pawn + oLoc, loc); if (oEye >= 0) Rd(pawn + oEye, eyeH);
    { float hz; if (false && firstInFrame && HeadBoneZ(pawn, hz)) { float off = hz + gEyeAboveHead - loc[2];
        static DWORD measureUntil; static float sumOff; static int nOff; DWORD nowM = GetTickCount(); bool freeM = (int32_t)(nowM - gOutsideUntil) > 3000 && !gStruggleMove && !gAnimViewBack && !gAnimMove && !gEnterRigMove;
        static uint8_t* clsSeen[16]; static float clsOff[16], clsRef[16]; static int nCls; static bool known; uint8_t* clsM = ObjClass(pawn);
        if (gHeadMeasureFor != pawn) { gHeadMeasureFor = pawn; measureUntil = 0; nOff = 0; sumOff = 0; known = false; gHeadOff = -1.f; for (int c = 0; c < nCls; c++) if (clsSeen[c] == clsM) { gHeadOff = clsOff[c]; gHeadRef = clsRef[c]; known = true; Log("eye height: %.0f again for this kind of character", gHeadOff); } }
        if (!known && !measureUntil && freeM) measureUntil = nowM + 5000;
        if (measureUntil && !freeM && (int32_t)(nowM - measureUntil) < 0) { measureUntil = 0; nOff = 0; sumOff = 0; }
        if (!known && measureUntil && (int32_t)(nowM - measureUntil) >= 0) { float avg = nOff ? sumOff / nOff : -1.f;
          if (avg > 0 && (eyeH <= 0 || fabsf(avg - eyeH) <= 15.f)) { gHeadOff = avg; gHeadRef = eyeH; known = true; if (nCls < 16) { clsSeen[nCls] = clsM; clsRef[nCls] = eyeH; clsOff[nCls++] = avg; } Log("eye height: kept %.0f for this character (game %.0f)", avg, eyeH); }
          else { Log("eye height: head average %.0f too far from the game %.0f, measuring again", avg, eyeH); }
          measureUntil = 0; nOff = 0; sumOff = 0; }
        if (!known && off > 20.f && off < 250.f && measureUntil && (int32_t)(nowM - measureUntil) < 0) { sumOff += off; nOff++; } }
      if (gHeadOff > 0) { float g = eyeH; eyeH = gHeadOff + (gHeadRef > 0 && g > 0 ? g - gHeadRef : 0.f);
        static float lastG; static DWORD tG; if (fabsf(g - lastG) > 5.f && GetTickCount() - tG > 2000) { tG = GetTickCount(); Log("eye height: game now %.0f (measured at %.0f), view %.0f", g, gHeadRef, eyeH); } lastG = g; } }
    eyeH = kFixedEyeH;
    base = { loc[0], loc[1], loc[2] + eyeH };
    { V3 hb; static V3 hs; static bool hHave; static uint32_t hStep; static double hT;
      if (!gHeadFollowMove) hHave = false;
      if (gHeadFollowMove && HeadBonePos(pawn, hb)) { if (gStepId != hStep || !hHave) { hStep = gStepId; double nt = Now(); float ddx = hb.x - hs.x, ddy = hb.y - hs.y, ddz = hb.z - hs.z;
          if (!hHave || ddx * ddx + ddy * ddy + ddz * ddz > 150.f * 150.f || nt - hT > 500.0) hs = hb; else { float k = 1.f - expf(-(float)(nt - hT) / 150.f); hs.x += ddx * k; hs.y += ddy * k; hs.z += ddz * k; }
          hT = nt; hHave = true; }
        base = hs; } else
    if (gStruggleMove || gAnimViewBack) { V3 bk = YawBy({ -gAnimBack, 0.f, 0.f }, Y2R(gBaseYaw));
      base.x += bk.x; base.y += bk.y; } }
    { static float sz; static double tz; static uint32_t zStep; static bool zHave; double nt = Now();
      if (gStepId != zStep || !zHave) { zStep = gStepId;
        if (!zHave || fabsf(base.z - sz) > 60.f || nt - tz > 500.0) sz = base.z; else sz += (base.z - sz) * (1.f - expf(-(float)(nt - tz) / 60.f));
        tz = nt; zHave = true; }
      base.z = sz; }
    gBaseNow = base;
    gBaseLoc = base;
    if (gStruggleMove || gAnimMove) {
      ReleaseRig(); ReleaseWeapon(); if (gHiddenN) ShowBody(); if (S) S->ammoMag = -1;
      uint8_t* mesh = nullptr; Rd(pawn + oMesh, mesh);
      bool headAway = false; { V3 hp; if (!gStruggleMove && HeadBonePos(pawn, hp)) { float dx = hp.x - base.x, dy = hp.y - base.y, dz = hp.z - base.z; float d = sqrtf(dx * dx + dy * dy + dz * dz); headAway = gHeadOffMesh ? d > 30.f : d > 20.f; } }
      if (headAway) { if (gHeadOffMesh) { ShowHead(); static int lg; if (lg++ < 10) Log("scripted animation: head away from the view, shown"); } }
      else if (mesh && mesh != gHeadOffMesh && F.hideBone && gHeadName) { struct { int n[2]; int opt; int pad[3]; } q{}; q.n[0] = gHeadName; CallFn(mesh, F.hideBone, &q); gHeadOffMesh = mesh; Log("scripted animation: the body plays it, head hidden"); }
    } else {
      ShowHead();
      { ModClock mb(gModBody); HideBody(pawn); ForceDetail(pawn); }
      { static int placedYaw; static V3 placedBase; static bool placed; if (firstInFrame || !placed || gBaseYaw != placedYaw || placedBase.x != gBaseNow.x || placedBase.y != gBaseNow.y || placedBase.z != gBaseNow.z) { placedYaw = gBaseYaw; placedBase = gBaseNow; placed = true; ModClock mw(gModWeapon); DriveWeapon(pawn, aim, valid); } }
    }
  }
  gBaseLoc = base;
  if (firstInFrame) { ModClock ms(gModSnow); MoveSnow(); }
  if (firstInFrame && S && S->mode == MODE_STEREO) {
    static int oBright = -2, oEnabled = -1, oFunc = -1, oLtw = -1; static uint32_t mEnabled; static ClassVerdict* cvLc = new ClassVerdict();
    if (oBright == -2) { oBright = PropOff("FloatProperty", "Engine.LightComponent.Brightness"); oFunc = PropOff("ObjectProperty", "Engine.LightComponent.Function"); oLtw = PropOff("StructProperty", "Engine.LightComponent.LightToWorld");
      uint8_t* bp = FindByPath("BoolProperty", "Engine.LightComponent.bEnabled"); if (bp) { Rd(bp + oPropOff, oEnabled); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(bp + k, v); if (v && !(v & (v - 1))) { mEnabled = v; break; } } }
      Log("light watch: brightness 0x%x, enabled 0x%x mask 0x%x, function 0x%x, position 0x%x", oBright, oEnabled, mEnabled, oFunc, oLtw); }
    struct LW { uint8_t* c; int idx; float b, bMin, bMax; bool on; int changes; DWORD first; bool told, hold; };
    static LW lw[64]; static int lwN; static int cur; static DWORD tSample;
    if (oBright >= 0 && oLtw >= 0) {
      int count = gObjects->num;
      static uint32_t scanTick; double tScan = Now();
      if ((scanTick++ & 3) == 0) for (int s = 0; s < 4000; s++) { if (cur >= count) cur = 0; int i = cur++; uint8_t* o = ObjQ(i); if (!o) continue; uint8_t* k = ClassQ(o); if (!k) continue;
        if (!ClassMatters(*cvLc, k, [](const char* n) { return strstr(n, "LightComponent") != nullptr; })) continue;
        if (!strncmp(ObjName(o), "Default__", 9)) continue;
        float m[16]; if (!Rd(o + oLtw, m)) continue; float dx = m[12] - gBaseLoc.x, dy = m[13] - gBaseLoc.y, dz = m[14] - gBaseLoc.z; if (dx * dx + dy * dy + dz * dz > 1500.f * 1500.f) continue;
        bool known = false; for (int n = 0; n < lwN; n++) if (lw[n].c == o) known = true; if (known) continue;
        if (lwN >= 64) { int farI = -1; float fd = 0; for (int n = 0; n < lwN; n++) { float mm[16]; if (Obj(lw[n].idx) != lw[n].c || !Rd(lw[n].c + oLtw, mm)) { farI = n; break; } float ex = mm[12] - gBaseLoc.x, ey = mm[13] - gBaseLoc.y, ez = mm[14] - gBaseLoc.z, d2 = ex * ex + ey * ey + ez * ez; if (d2 > fd) { fd = d2; farI = n; } } if (farI < 0) continue; lw[farI] = lw[--lwN]; }
        float b = 0; Rd(o + oBright, b); uint32_t f = 0; if (oEnabled >= 0) Rd(o + oEnabled, f); lw[lwN++] = { o, i, b, b, b, (f & mEnabled) != 0, 0, 0, false }; }
      gModLamp += Now() - tScan;
      DWORD nw = GetTickCount();
      static uint8_t* setProps = (uint8_t*)1; static int oColor = -2;
      if (setProps == (uint8_t*)1) { setProps = FindByPath("Function", "Engine.LightComponent.SetLightProperties"); oColor = PropOff("StructProperty", "Engine.LightComponent.LightColor"); Log("light changes through %p, colour 0x%x", setProps, oColor); }
      auto LevelLamp = [](uint8_t* c) { uint8_t* own = nullptr; if (oCompOwner >= 0) Rd(c + oCompOwner, own); if (!own || !Readable(own, 0x40) || !ObjClass(own)) return false; const char* on = ObjName(ObjClass(own)); return strstr(on, "Light") && !strstr(on, "Pawn"); };
      auto SetLight = [&](uint8_t* c, float b, uint8_t* fnNew) { struct { float b; uint32_t col; uint8_t* fn; int pad[4]; } q{}; q.b = b; Rd(c + oColor, q.col); q.fn = fnNew; CallFn(c, setProps, &q); };
      gSetLightFn = setProps; gLightColorOff = oColor; gBrightOff = oBright; gLightFnOff = oFunc;
      HoldLamps(0);
      if (nw - tSample >= 100) { tSample = nw;
        for (int n = 0; n < lwN; ) { LW& L = lw[n]; if (Obj(L.idx) != L.c) { L = lw[--lwN]; continue; }
          float b = 0; Rd(L.c + oBright, b); uint32_t f = 0; if (oEnabled >= 0) Rd(L.c + oEnabled, f); bool on = (f & mEnabled) != 0;
          if (fabsf(b - L.b) > 0.01f || on != L.on) { if (!L.changes || nw - L.first > 5000) { L.first = nw; L.changes = 0; } L.changes++; }
          L.b = b; L.on = on; if (b < L.bMin) L.bMin = b; if (b > L.bMax) L.bMax = b;
          uint8_t* fnc = nullptr; if (oFunc >= 0) Rd(L.c + oFunc, fnc);
          static uint8_t* tried[128]; static int triedN; bool once = true; if (fnc) for (int t = 0; t < triedN; t++) if (tried[t] == L.c) once = false;
          if (fnc && once && triedN < 128 && LevelLamp(L.c)) { tried[triedN++] = L.c;
            if (setProps && oColor >= 0) { uint8_t* own = nullptr; if (oCompOwner >= 0) Rd(L.c + oCompOwner, own);
              Log("light function taken off: %s (%s) of %s, function %s, brightness %.2f", ObjName(L.c), ObjName(ClassQ(L.c)), own && Readable(own, 0x40) && ObjClass(own) ? ObjName(ObjClass(own)) : "-", ObjPath(fnc).c_str(), b);
              SetLight(L.c, b, nullptr);
              uint8_t* after = nullptr; Rd(L.c + oFunc, after); if (after) { static int lg; if (lg++ < 5) Log("light function still there after the call"); } fnc = nullptr; } }
          if (!L.told && L.changes >= 4) { L.told = true; uint8_t* own = nullptr; if (oCompOwner >= 0) Rd(L.c + oCompOwner, own); L.hold = LevelLamp(L.c); if (L.hold && gHoldN < 16) gHoldL[gHoldN++] = { L.c, L.idx, L.bMax, 0, 0, false };
            Log("flickering light: %s (%s) of %s, brightness %.2f to %.2f, now %s, light function %s%s", ObjName(L.c), ObjName(ClassQ(L.c)), own && Readable(own, 0x40) && ObjClass(own) ? ObjName(ObjClass(own)) : "-", L.bMin, L.bMax, on ? "on" : "off", fnc && Readable(fnc, 0x40) ? ObjName(fnc) : "none", L.hold ? ", held at its brightest from now on" : ", left alone (not a lamp of the level)"); }
          n++; }
        } } }
  V3 off = PoseOffset(eye, gBaseYaw);
  outLoc[0] = base.x + off.x; outLoc[1] = base.y + off.y; outLoc[2] = base.z + off.z;
  Rot r = PoseRot(eye, gBaseYaw);
  outRot[0] = r.p; outRot[1] = r.y; outRot[2] = r.r;
  gCur.eye = gCurEye; gCur.stereo = 1; gCur.pose = raw; gCur.src = gSrc; gCur.yaw = gBaseYaw;
}

static void ApplyEdgeSmoothing() {
  if (gPpCursor >= 0) {
    int count = gObjects->num, end = gPpCursor + 6000; if (end > count) end = count;
    for (int i = gPpCursor; i < end; i++) {
      uint8_t* o = ObjQ(i); if (!o) continue; uint8_t* k = ClassQ(o); if (!k) continue; const char* cn = ObjName(k);
      if ((strstr(cn, "UberPostProcessEffect") || strstr(cn, "MotionBlurEffect") || strstr(cn, "AmbientOcclusionEffect")) && strncmp(ObjName(o), "Default__", 9)) gPpFx.push_back({ o, i });
    }
    gPpCursor = end >= count ? -1 : end;
    if (gPpCursor >= 0) return;
  }
  if (gAaLeft <= 0 || (int32_t)(GetTickCount() - gAaAt) < 0) return;
  gAaLeft--; gAaAt = GetTickCount() + 3000; int n = 0, ao = 0, offN = 0, aoN = 0;
  for (auto& fx : gPpFx) {
    uint8_t* o = fx.o; if (Obj(fx.idx) != o) continue; uint8_t* k = ObjClass(o); if (!k) continue;
    const char* cn = ObjName(k); bool uber = strstr(cn, "UberPostProcessEffect") != nullptr;
    if (strstr(cn, "AmbientOcclusionEffect")) {
      if (oAoQuality >= 0) { uint8_t q = 0; if (Rd(o + oAoQuality, q) && q == 0) { *(o + oAoQuality) = 1; aoN++; } }
      continue;
    }
    {
      if (uber) { uint8_t v = 0; if (Rd(o + 0xf9, v)) { if (v == 0) offN++; else { *(o + 0xf9) = 3; n++; } } }
      if (oBlurAmt >= 0) { float was = 0; Rd(o + oBlurAmt, was); if (was != 0.f) { if (ao < 4) Log("motion blur amount of %s was %.2f, now 0", ObjName(o), was); *(float*)(o + oBlurAmt) = 0.f; ao++; } }
    }
  }
  Log("edge smoothing: level 3 on %d effects, %d off and left off, motion blur amount cleared on %d, ambient occlusion medium on %d", n, offN, ao, aoN);
}
static uint8_t* gFe; static int gFeIdx = -1; static bool gCursorBusy; static uint32_t gCursorShows;
static void CatchFrontEnd(void* self, uint8_t* node) {
  if ((uint8_t*)self == gFe || !F.showCursor || gWantMode != MODE_SCREEN || ObjOuter(node) != ObjOuter(F.showCursor)) return;
  int idx = -1; if (!Rd((uint8_t*)self + 0x1c, idx) || Obj(idx) != (uint8_t*)self) return;
  gFeIdx = idx; gFe = (uint8_t*)self; static int lgFe; if (lgFe++ < 12) Log("menu cursor: menu manager %p, class %s", gFe, ObjName(ObjClass(gFe)));
}
static void DumpMenuSwfs() {
  static std::vector<std::string> done; int nDump = 0; wchar_t dir[MAX_PATH] = {}; GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
  for (int i = 0; i < gObjects->num && nDump < 12; i++) { uint8_t* o = Obj(i); if (!o || !ObjClass(o) || strcmp(ObjName(ObjClass(o)), "SwfMovie")) continue; const char* on = ObjName(o);
    if (!strstr(on, "ause") && !strstr(on, "Front") && !strstr(on, "Menu") && !strstr(on, "JobLog")) continue;
    if (std::find(done.begin(), done.end(), std::string(on)) != done.end()) continue;
    for (int k = 0x30; k <= 0x200; k += 4) { uint8_t* dp = nullptr; int num = 0, mx = 0; Rd(o + k, dp); Rd(o + k + 4, num); Rd(o + k + 8, mx);
      if (!dp || num < 64 || num > 64 * 1024 * 1024 || mx < num || !Readable(dp, 8)) continue;
      if (!((dp[1] == 'W' && dp[2] == 'S') || (dp[1] == 'F' && dp[2] == 'X'))) continue;
      if (!Readable(dp, num)) continue;
      wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\LP3VR\\swf-%hs.bin", dir, on); FILE* fp = _wfopen(p, L"wb"); if (fp) { fwrite(dp, 1, num, fp); fclose(fp); nDump++; done.push_back(on); Log("menu cursor: flash file %s written (%d bytes, %c%c%c)", on, num, dp[0], dp[1], dp[2]); } break; } }
  if (nDump) Log("menu cursor: %d flash files written", nDump);
}
static std::vector<std::pair<uint8_t*, int>> gMenuObjs;static void HideMenuCursor() {
  if (gWantMode != MODE_SCREEN || !F.showCursor) return;
  static DWORD tCall, tScan; DWORD now = GetTickCount();
  if (now == tCall) return;
  tCall = now;
  { static int scanPos; static std::vector<std::pair<uint8_t*, int>> next; (void)tScan;
    int end = scanPos + 2000; if (end > gObjects->num) end = gObjects->num;
    for (int i = scanPos; i < end; i++) { uint8_t* o = Obj(i); if (!o) continue; uint8_t* c = ObjClass(o); if (!c || !ClassMatters(gMenuCv, c, [](const char* n) { return !strncmp(n, "LPGFxMoviePlayer", 16) && !strstr(n, "HUD"); })) continue; const char* cn = ObjName(c);
      if (!strncmp(ObjName(o), "Default__", 9)) continue;
      next.push_back({ o, i }); static int lg; if (lg++ < 12) Log("menu cursor: also hidden on %s", cn); }
    scanPos = end; if (scanPos >= gObjects->num) { scanPos = 0; gMenuObjs.swap(next); next.clear();
       } }
  gCursorBusy = true; int a[1] = { 0 };
  static DWORD tFe; if (gFe && now - tFe >= 100) { tFe = now; if (Obj(gFeIdx) != gFe) gFe = nullptr; else CallFn(gFe, F.showCursor, a); }
  static DWORD tOthers; if (now - tOthers < 500) { gCursorBusy = false; return; } tOthers = now;
  auto isOpen = [](uint8_t* o) { if (oMovieOpen < 0 || !mMovieOpen) return true; uint32_t f = 0; return Rd(o + oMovieOpen, f) && (f & mMovieOpen) != 0; };
  for (auto& m : gMenuObjs) if (Obj(m.second) == m.first && isOpen(m.first)) CallFn(m.first, F.showCursor, a);
  static uint8_t *fnGetObj, *fnSetBool; static bool fnInit; if (!fnInit) { fnInit = true; fnGetObj = FindByPath("Function", "GFxUI.GFxMoviePlayer.GetVariableObject"); fnSetBool = FindByPath("Function", "GFxUI.GFxMoviePlayer.SetVariableBool"); Log("menu cursor: flash access %p %p", fnGetObj, fnSetBool); }
  static const wchar_t* kNames[] = { L"_root.cursor", L"_root.Cursor", L"_root.mouseCursor", L"_root.MouseCursor", L"_root.cursor_mc", L"_root.cursorMC", L"_root.mcCursor", L"_root.Cursor_mc", L"_root.mCursor", L"_root.customCursor", L"_root.pointer", L"_root.Pointer", L"_root.arrow", L"_root.mouse", L"_root.cursorClip", L"_root.cursor_clip", L"_root.CursorMC", L"_root.mc_cursor", L"_root.cursorHolder", L"_root.mouse_mc", L"_level1.cursor", L"_level2.cursor", L"_level3.cursor", L"_level4.cursor", L"_level5.cursor", L"_root.menu.cursor", L"_root.content.cursor", L"_root.container.cursor" };
  const int kNameN = (int)(sizeof kNames / sizeof kNames[0]);
  static uint8_t* probed[32]; static uint32_t found[32]; static DWORD probeAt[32]; static int tries[32], nProbed;
  if (fnGetObj && fnSetBool) for (auto& m : gMenuObjs) { if (Obj(m.second) != m.first || !isOpen(m.first)) continue;
    int slot = -1; for (int q = 0; q < nProbed; q++) if (probed[q] == m.first) slot = q;
    bool again = slot >= 0 && !found[slot] && tries[slot] < 6 && now - probeAt[slot] > 500;
    if (slot < 0 || again) { if (slot < 0) { slot = nProbed < 32 ? nProbed++ : 31; probed[slot] = m.first; found[slot] = 0; tries[slot] = 0; } probeAt[slot] = now; tries[slot]++;
      for (int q = 0; q < kNameN; q++) { struct { const wchar_t* d; int n, mx; void* cls; uint8_t* ret; int pad[4]; } p{}; p.d = kNames[q]; p.n = p.mx = (int)wcslen(kNames[q]) + 1; CallFn(m.first, fnGetObj, &p);
        if (p.ret) { found[slot] |= 1u << q; Log("menu cursor: %s has %ls", ObjName(ObjClass(m.first)), kNames[q]); } }
      if (!found[slot] && !again) Log("menu cursor: none of the arrow names in %s yet", ObjName(ObjClass(m.first))); }
    { static const wchar_t kVis[] = L"_root.cursor._visible"; struct { const wchar_t* d; int n, mx; int b; int pad[4]; } p{}; p.d = kVis; p.n = p.mx = (int)wcslen(kVis) + 1; p.b = 0; CallFn(m.first, fnSetBool, &p); }
    for (int q = 1; q < kNameN; q++) if (found[slot] & (1u << q)) { wchar_t path[64]; _snwprintf(path, 64, L"%ls._visible", kNames[q]); struct { const wchar_t* d; int n, mx; int b; int pad[4]; } p{}; p.d = path; p.n = p.mx = (int)wcslen(path) + 1; p.b = 0; CallFn(m.first, fnSetBool, &p); } }
  gCursorBusy = false;
}
static uint32_t gDiagPair; static uint32_t gDiagV, gDiagP, gDiagS, gDiagE; static char gDiagLine[300]; static int gDiagO;
static void PairDiag(int pass) {
  return;
  if (gPairs < 300 || gPairs > 311) return;
  if (pass == 0) gDiagO = snprintf(gDiagLine, sizeof gDiagLine, "pair check (thread %lu):", GetCurrentThreadId());
  else gDiagO += snprintf(gDiagLine + gDiagO, sizeof gDiagLine - gDiagO, " pass %d: views %u ends %u eye %u->%u serial %u->%u |", pass, gViewCalls - gDiagV, gPostCalls - gDiagP, gDiagE, gCurEye, gDiagS, gPushSerial);
  gDiagV = gViewCalls; gDiagP = gPostCalls; gDiagS = gPushSerial; gDiagE = gCurEye;
  if (pass == 2) Log("%s", gDiagLine);
}
static void DrawEyeMarker(uint8_t* canvas) {
  if (!canvas || !gLastTagStereo || !Alive(canvas)) return;
  static uint8_t *fPos, *fCol, *fRect; static int oDefTex = -2, oClipX = -2, oClipY = -2;
  if (oDefTex == -2) { fPos = FindByPath("Function", "Engine.Canvas.SetPos"); fCol = FindByPath("Function", "Engine.Canvas.SetDrawColor"); fRect = FindByPath("Function", "Engine.Canvas.DrawRect");
    oDefTex = PropOff("ObjectProperty", "Engine.Canvas.DefaultTexture"); oClipX = PropOff("FloatProperty", "Engine.Canvas.ClipX"); oClipY = PropOff("FloatProperty", "Engine.Canvas.ClipY");
    Log("eye mark: functions %p %p %p, texture 0x%x, size 0x%x 0x%x", fPos, fCol, fRect, oDefTex, oClipX, oClipY); }
  if (!fPos || !fCol || !fRect || oDefTex < 0 || oClipX < 0 || oClipY < 0) return;
  float w = 0, h = 0; Rd(canvas + oClipX, w); Rd(canvas + oClipY, h); if (w < 64 || h < 64) return;
  float side = w < h ? w : h, band = side * SideBand(); float x = (w - band) / 2.f + 2.f, y = (h - side) / 2.f + side - 6.f;
  uint8_t* tex = nullptr; Rd(canvas + oDefTex, tex);
  struct { float x, y, z; } p{ x, y, 1.f }; CallFn(canvas, fPos, &p);
  struct { uint8_t r, g, b, a; int pad[2]; } c{ (uint8_t)(gLastTagEye ? 255 : 0), (uint8_t)((gLastTagSerial & 3) * 85), 200, 255 }; CallFn(canvas, fCol, &c);
  struct { float w, h; uint8_t* t; int pad[2]; } r{ 4.f, 4.f, tex }; CallFn(canvas, fRect, &r);
}
static void OnPostRender() {
  {
    static float mxXY, mxZ; static uint32_t nOff, nAll; static DWORD tL; if (gLastPawn && S && S->mode == MODE_STEREO && gViewSincePush) { float pl[3] = {}; Rd(gLastPawn + oLoc, pl);
      float dx = pl[0] - gBaseLoc.x, dy = pl[1] - gBaseLoc.y, dz = pl[2] + kFixedEyeH - gBaseLoc.z; float dxy = sqrtf(dx * dx + dy * dy); nAll++;
      if (dxy < 500.f) { if (dxy > mxXY) mxXY = dxy; if (fabsf(dz) > mxZ && fabsf(dz) < 500.f) mxZ = fabsf(dz); if (dxy > 1.f || fabsf(dz) > 1.f) nOff++; } }
    if (GetTickCount() - tL > 10000) { tL = GetTickCount(); if (nAll) Log("place check: camera place off the character after drawing in %u of %u pictures, up to %.1f sideways and %.1f up or down", nOff, nAll, mxXY, mxZ); mxXY = mxZ = 0; nOff = nAll = 0; } }
  if (false)   {
    static int oL2W = -2; if (oL2W == -2) { oL2W = PropOff("StructProperty", "Engine.PrimitiveComponent.LocalToWorld"); Log("weapon lag check: LocalToWorld at %d", oL2W); }
    static float prevT[3]; static int told; static uint32_t nF;
    if (gCoverLog > 0 && oL2W >= 0 && gWeapSetM && Alive(gWeapSetM)) { static uint32_t nC; if (++nC % 7 == 0) { gCoverLog--; float mx[16] = {}; Rd(gWeapSetM + oL2W, mx); float pl[3] = {}; if (gLastPawn) Rd(gLastPawn + oLoc, pl);
      static int oAbsT = -2; if (oAbsT == -2) oAbsT = PropOff("BoolProperty", "Engine.PrimitiveComponent.AbsoluteTranslation"); uint32_t ab = 0; if (oAbsT >= 0) Rd(gWeapSetM + oAbsT, ab);
      if (gCoverLog == 20 && gLastPawn) { uint8_t* pm = nullptr; Rd(gLastPawn + oMesh, pm); struct { uint8_t* d; int n, mx; } at{}; if (pm) Rd(pm + 0x31c, at);
        Log("cover check: character mesh %p has %d attachments", pm, at.n);
        for (int i = 0; i < at.n && i < 24 && at.d; i++) { uint8_t e[0x30] = {}; if (!Rd(at.d + i * 0x30, e)) break; uint8_t* c = *(uint8_t**)e; int nm = *(int*)(e + 4); float* rl = (float*)(e + 0xc); int* rr = (int*)(e + 0x18);
          Log("cover check:   %d: %p %s on bone %s, relative %.0f %.0f %.0f rot %d %d %d%s", i, c, c && Alive(c) && ObjClass(c) ? ObjName(ObjClass(c)) : "?", NameStr(nm), rl[0], rl[1], rl[2], rr[0], rr[1], rr[2], c == gWeapSetM ? "  <- the weapon" : ""); } }
      { float tr[3] = {}; Rd(gWeapSetM + 0x1d4, tr); static int oTr = -2; if (oTr == -2) oTr = PropOff("StructProperty", "Engine.PrimitiveComponent.Translation"); if (oTr >= 0) Rd(gWeapSetM + oTr, tr);
        Log("cover check: right after the update %.0f %.0f %.0f, translation field %.0f %.0f %.0f (field %d)", gAfterForce[0], gAfterForce[1], gAfterForce[2], tr[0], tr[1], tr[2], oTr); }
      Log("cover check: weapon put at %.0f %.0f %.0f, drawn at %.0f %.0f %.0f | view base %.0f %.0f %.0f, character %.0f %.0f %.0f | base yaw %d | absolute flags 0x%x (field %d) | weapon mesh %p", gWeapSetT[0], gWeapSetT[1], gWeapSetT[2], mx[12], mx[13], mx[14], gBaseLoc.x, gBaseLoc.y, gBaseLoc.z, pl[0], pl[1], pl[2], (int)gBaseYaw, ab, oAbsT, gWeapSetM); } }
    if (oL2W >= 0 && gWeapSetM && Alive(gWeapSetM) && told < 80) { float mx[16] = {}; Rd(gWeapSetM + oL2W, mx);
      float dx = gWeapSetT[0] - prevT[0], dy = gWeapSetT[1] - prevT[1]; float step = sqrtf(dx * dx + dy * dy);
      if (++nF % (step > 0.5f ? 7 : 401) == 0) { told++; float ex = mx[12] - gWeapSetT[0], ey = mx[13] - gWeapSetT[1], px = mx[12] - prevT[0], py = mx[13] - prevT[1];
        float hd[2] = { -1.f, -1.f }; if (gRigMesh && oSB >= 0) { uint8_t* sb = nullptr; Rd(gRigMesh + oSB, sb); float bm[16]; if (sb && Rd(gRigMesh + oL2W, bm)) for (int s = 0; s < 2; s++) if (gBoneMid[s] >= 0) { float b[8]; if (Rd(sb + gBoneMid[s] * 32, b)) {
          float hx = bm[12] + bm[0] * b[4] + bm[4] * b[5] + bm[8] * b[6], hy = bm[13] + bm[1] * b[4] + bm[5] * b[5] + bm[9] * b[6], hz = bm[14] + bm[2] * b[4] + bm[6] * b[5] + bm[10] * b[6];
          hd[s] = sqrtf((hx - gWeapSetT[0]) * (hx - gWeapSetT[0]) + (hy - gWeapSetT[1]) * (hy - gWeapSetT[1]) + (hz - gWeapSetT[2]) * (hz - gWeapSetT[2])); } } }
        Log("weapon lag check: step %.1f, drawn place off from this frame by %.1f, from the frame before by %.1f (pair %d) | hands from the weapon place: left %.1f right %.1f", step, sqrtf(ex * ex + ey * ey), sqrtf(px * px + py * py), gPairActive ? 1 : 0, hd[0], hd[1]); } }
    prevT[0] = gWeapSetT[0]; prevT[1] = gWeapSetT[1]; prevT[2] = gWeapSetT[2]; }
  if (false)   {
    static int toldS; static uint32_t nS; if (S && S->mode == MODE_STEREO && toldS < 2 && ++nS % 1500 == 300) { toldS++;
      volatile uint32_t here = 0; const uint32_t* sp = (const uint32_t*)&here; char line[1400]; int o = snprintf(line, sizeof line, "stack callers at drawing (3D, thread %lu):", GetCurrentThreadId()); int found = 0;
      for (int i = 0; i < 3000 && found < 40 && o < (int)sizeof line - 24; i++) { uint32_t v = 0; if (!Rd(sp + i, v)) break; uint8_t* a = (uint8_t*)(uintptr_t)v;
        if (a < gModBase + 0x1000 || a >= gModBase + gModSize) continue; uint8_t b[7] = {}; if (!Rd(a - 7, b)) continue;
        bool call = b[2] == 0xE8 || (b[1] == 0xFF && (b[2] & 0x38) == 0x10) || (b[4] == 0xFF && (b[5] & 0x38) == 0x10) || (b[5] == 0xFF && (b[6] & 0x38) == 0x10) || (b[3] == 0xFF && (b[4] & 0x38) == 0x10);
        if (call) { o += snprintf(line + o, sizeof line - o, " [%d]+0x%x", i * 4, (int)(a - gModBase)); found++; } }
      Log("%s", line); } }
  if (false)   {
    static uint32_t nCall; nCall++; static int told;
    if (told < 3 && (nCall == 200 || nCall == 3000 || nCall == 9000)) { told++; void* fr[40]; USHORT n = RtlCaptureStackBackTrace(0, 40, fr, nullptr);
      char line[900]; int o = snprintf(line, sizeof line, "call chain at drawing (call %u, mode %u, thread %lu):", nCall, S ? S->mode : 9u, GetCurrentThreadId());
      for (USHORT i = 0; i < n && o < (int)sizeof line - 16; i++) { uint8_t* a = (uint8_t*)fr[i]; if (a >= gModBase && a < gModBase + gModSize) o += snprintf(line + o, sizeof line - o, " +0x%x", (int)(a - gModBase)); else o += snprintf(line + o, sizeof line - o, " ."); }
      Log("%s", line); } }
  { ModClock mc2(gModCursor); HideMenuCursor(); }
  ApplyEdgeSmoothing();
  if (S && S->mode == MODE_STEREO) HoldLamps(1);
  if (!gViewSincePush) { LARGE_INTEGER qf2, qn2; QueryPerformanceFrequency(&qf2); RealQPC(&qn2); double ms = gLastPushQpc ? (double)(qn2.QuadPart - gLastPushQpc) * 1000.0 / (double)qf2.QuadPart : 1e9;
    if (ms >= 6.0 && S && S->mode == MODE_STEREO && !gPairActive) { FrameTag p{}; p.noview = 1; p.serial = ++gPushSerial; LONG hh = gQHead; gQ[hh % kQ] = p; MemoryBarrier(); gQHead = hh + 1; gLastPushQpc = qn2.QuadPart; gNoViewTags++; }
    return; }
  gViewSincePush = false;
  {
    static LARGE_INTEGER last, qf; LARGE_INTEGER qn; if (!qf.QuadPart) QueryPerformanceFrequency(&qf); RealQPC(&qn);
    double ms = (double)(qn.QuadPart - last.QuadPart) * 1000.0 / (double)qf.QuadPart;
    bool passStart = gPairActive && gPassEnds++ == 0;
    if (!passStart && last.QuadPart && ms < 4.0) { static uint32_t n; if (n++ < 5) Log("frame end %.1f ms after the last one, ignored", ms); return; }
    last = qn; }
  gPostCalls++;
  if (S && gCur.stereo) {
    LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); RealQPC(&qc);
    S->gameYaw = gCur.yaw; MemoryBarrier(); S->gameYawUs = (uint32_t)(uint64_t)((double)qc.QuadPart * 1000000.0 / (double)qf.QuadPart);
  }
  LONG h = gQHead;
  { LARGE_INTEGER q; RealQPC(&q); gLastPushQpc = q.QuadPart; }
  gCur.step = gStepCur; gCur.serial = ++gPushSerial; gLastTagSerial = gCur.serial; gLastTagEye = gCur.eye; gLastTagStereo = gCur.stereo != 0;
  gQ[h % kQ] = gCur;
  MemoryBarrier();
  gQHead = h + 1;
  if (gCur.stereo) gCurEye ^= 1;
  { bool want = S && S->syncEyes && gCur.stereo && !gTwoEyesHook && false;   static bool was; static float base = 1.f, wrote = -1.f; static int oTD = -2;
    if (oTD == -2 && (want || was)) oTD = PropOff("FloatProperty", "Engine.WorldInfo.TimeDilation");
    uint8_t* wi = nullptr; if (oTD >= 0 && oWI >= 0 && gLastPC && Alive(gLastPC)) Rd(gLastPC + oWI, wi); if (wi && !Alive(wi)) wi = nullptr;
    if (wi && (want || was)) { float cur = 1.f; Rd(wi + oTD, cur);
      if (wrote < 0.f || fabsf(cur - wrote) > 0.0005f) { if (cur > 0.05f && cur < 20.f) base = cur; }
      if (want) { gSyncPhase = was ? gSyncPhase ^ 1 : 0; wrote = base * (gSyncPhase ? 0.02f : 1.98f); } else wrote = base;
      *(float*)(wi + oTD) = wrote; if (!want) wrote = -1.f; }
    if (want && wi) { if (!gSyncPhase) { if (!++gStepId) gStepId = 1; gStepCur = gStepId; } } else if (!gTwoEyesHook) gStepCur = 0;
    gSyncActive = false;
    if (want != was) Log("synchronous eyes %s (time stretch field %d, world %p, base %.2f)", want ? "on: both eyes from the same game moment" : "off", oTD, wi, base); was = want; }
  if (S && S->wantEye) { gCurEye = (S->wantEye - 1) & 1; S->wantEye = 0; }
  gCur.stereo = 0;
  if (S) S->mode = gWantMode;
}

static bool PopTag(FrameTag& out) {
  LONG t = gQTail, h = gQHead;
  if (h - t > 6) { t = h - 1; }
  if (t == h) { gUnderflow++; return false; }
  out = gQ[t % kQ];
  gQTail = t + 1;
  return true;
}

static void AimRotator(int* out) {
  VrPose eye, raw, aim, grip; VrFov fov; uint32_t valid = 0;
  if (!ReadPoseBlock(eye, 0, raw, fov, aim, grip, valid) || !valid) return;
  Rot r = PoseRot(aim, gBaseYaw);
  out[0] = r.p; out[1] = r.y; out[2] = r.r;
  gAimCalls++;
}
static void AimOrigin(float* out) {
  VrPose eye, raw, aim, grip; VrFov fov; uint32_t valid = 0;
  if (!ReadPoseBlock(eye, 0, raw, fov, aim, grip, valid) || !valid) return;
  V3 o = PoseOffset(aim, gBaseYaw);
  out[0] = gBaseLoc.x + o.x; out[1] = gBaseLoc.y + o.y; out[2] = gBaseLoc.z + o.z;
}

static uint8_t* gViewLocFn[2]; static uint8_t* gMuzzleFn[2];
static void AimMuzzle(float* out) {
  VrPose eye, raw, aim, grip; VrFov fov; uint32_t valid = 0;
  if (!ReadPoseBlock(eye, 0, raw, fov, aim, grip, valid) || !valid) return;
  V3 o = PoseOffset(aim, gBaseYaw); V3 d = RotM(PoseRot(aim, gBaseYaw)).x;
  out[0] = gBaseLoc.x + o.x + d.x * gMuzzleLen; out[1] = gBaseLoc.y + o.y + d.y * gMuzzleLen; out[2] = gBaseLoc.z + o.z + d.z * gMuzzleLen;
}
static uint8_t* gSubFn[2];
static void PlaceSubtitles(float* p) {
  { static int lg; if (lg++ < 3) Log("subtitle region from the game %.2f %.2f - %.2f %.2f", p[0], p[1], p[2], p[3]); }
  if (gWantMode != MODE_STEREO || !gBigW || !gBigSide) return;
  float x0 = 0.5f - gHudScale * 0.5f, y0 = 0.5f - gHudScale * 0.5f + gHudShiftY + 0.10f;
  float mx0 = p[0], my0 = p[1], mx1 = p[2] > p[0] ? p[2] : 1.f, my1 = p[3] > p[1] ? p[3] : 1.f;
  p[0] = x0 + mx0 * gHudScale; p[1] = y0 + my0 * gHudScale; p[2] = x0 + mx1 * gHudScale; p[3] = y0 + my1 * gHudScale;
}
static uint8_t* ActorOwner(uint8_t* a) {
  if (oActorOwner < 0) { static DWORD tTry; if (GetTickCount() - tTry > 5000) { tTry = GetTickCount(); oActorOwner = PropOff("ObjectProperty", "Engine.Actor.Owner"); Log("actor owner field looked for again: %d", oActorOwner); } }
  int off = oActorOwner >= 0 ? oActorOwner : 156; uint8_t* o = nullptr; Rd(a + off, o);
  if (oActorOwner < 0 && o && !(Readable(o, 0x40) && ObjClass(o) && (strstr(ObjName(ObjClass(o)), "Pawn") || strstr(ObjName(ObjClass(o)), "Controller")))) o = nullptr;
  return o;
}
static void __fastcall HkPE(void* self, void* edx, void* fn, void* parms, void* res) {
  gPeCalls++;
  oPE(self, edx, fn, parms, res);
  if (false)   {
    static int nB; uint8_t* sc = self ? ObjClass((uint8_t*)self) : nullptr;
    if (nB < 300 && sc && !strncmp(ObjName(sc), "LPProj_Bolt", 11) && fn) { const char* fnm = ObjName((uint8_t*)fn);
      if (!strcmp(fnm, "InitTuneData") && parms) { static int toldT; uint8_t* td = nullptr; Rd(parms, td); float v[5] = {}; uint32_t b = 0;
        if (!toldT++ && td && Rd(td + 0x430, v) && Rd(td + 0x444, b)) Log("bolt fuse: in flight radius %.0f height %.0f, resting radius %.0f height %.0f, delay %.2f, explode on contact %u", v[0], v[1], v[2], v[3], v[4], b & 1); }
      static const char* const quiet[] = { "ReceivedNewOwner", "PreBeginPlay", "GetMasterTuneDataReference", "InitTuneData", "GainedChild", "Attach", "Detach", "SetInitialState", "CollisionChanged" };
      bool q = strstr(fnm, "Tick") != nullptr; for (const char* s : quiet) if (!strcmp(fnm, s)) q = true;
      if (!q && !strcmp(fnm, "Touch") && parms) { uint8_t* o = nullptr; Rd(parms, o); if (o && Alive(o) && ObjClass(o) && strstr(ObjName(ObjClass(o)), "Trigger")) q = true; }
      if (!q) { nB++; float bl[3] = {}, pl[3] = {}, ol[3] = {}; Rd((uint8_t*)self + oLoc, bl); if (gLastPawn) Rd(gLastPawn + oLoc, pl);
        uint8_t* o = nullptr; if (parms) Rd(parms, o); const char* on = "-"; float od = -1.f;
        if (o && Alive(o) && ObjClass(o)) { on = ObjName(ObjClass(o)); if (Rd(o + oLoc, ol)) od = sqrtf((ol[0] - pl[0]) * (ol[0] - pl[0]) + (ol[1] - pl[1]) * (ol[1] - pl[1]) + (ol[2] - pl[2]) * (ol[2] - pl[2])); }
        float bd = sqrtf((bl[0] - pl[0]) * (bl[0] - pl[0]) + (bl[1] - pl[1]) * (bl[1] - pl[1]) + (bl[2] - pl[2]) * (bl[2] - pl[2]));
        Log("bolt %p: %s | bolt %.0f from the player | first parameter %s, %.0f from the player", self, fnm, bd, on, od);
        if (!strcmp(fnm, "PostBeginPlay") || !strcmp(fnm, "HitWall") || !strcmp(fnm, "Touch")) { static int oVel = -2; if (oVel == -2) oVel = PropOff("StructProperty", "Engine.Actor.Velocity");
          float v[3] = {}; if (oVel >= 0) Rd((uint8_t*)self + oVel, v); float vl = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
          float c = vl > 1.f ? (v[0] * gAimDir.x + v[1] * gAimDir.y + v[2] * gAimDir.z) / vl : 0.f; if (c > 1.f) c = 1.f; if (c < -1.f) c = -1.f;
          float lx = gLaserEnd.x - pl[0], ly = gLaserEnd.y - pl[1], lz = gLaserEnd.z - pl[2]; float hx = bl[0] - gLaserEnd.x, hy = bl[1] - gLaserEnd.y, hz = bl[2] - gLaserEnd.z;
          Log("bolt %p:   speed %.0f, %.1f deg off the laser, falling %.0f | laser end %.0f from the player, bolt %.0f from the laser end", self, vl, acosf(c) * 57.3f, -v[2], sqrtf(lx * lx + ly * ly + lz * lz), sqrtf(hx * hx + hy * hy + hz * hz)); } } } }
  { bool mine = fn == F.view || fn == F.ftTouch || fn == F.ftUnTouch || fn == F.fovPC || fn == F.fovCam || fn == gSubFn[0] || fn == gSubFn[1];
    for (int i = 0; !mine && i < F.postN; i++) mine = fn == F.post[i];
    for (int i = 0; !mine && i < F.tickN; i++) mine = fn == F.ticks[i];
    static const bool kEarlyOut = true;
    if (kEarlyOut && !mine) return; }
  ModClock mc(gModPE);
  if (parms && (fn == F.ftTouch || fn == F.ftUnTouch) && fn) { void* other = *(void**)parms; if (other == gLastPawn) { gFastTravelZone = fn == F.ftTouch; Log("fast travel zone: %d", gFastTravelZone); } }
  if (!parms && fn != F.post[0]) { for (int i = 0; i < F.postN; i++) if (fn == F.post[i]) OnPostRender(); return; }
  if (fn == F.view) { ModClock m2(gModView); OnViewPoint((uint8_t*)self, (uint8_t*)parms); return; }
  if ((fn == gSubFn[0] || fn == gSubFn[1]) && fn && parms) { PlaceSubtitles((float*)parms); return; }
  for (int i = 0; i < F.tickN; i++) if (fn == F.ticks[i]) { gTickSeen++; ModClock m3(gModLaser); TraceLaser(); return; }
  if ((fn == F.fovPC || fn == F.fovCam) && gWantMode == MODE_STEREO && HostLive()) { *(float*)parms = gFovDeg; gFovCalls++; return; }
  for (int i = 0; i < F.postN; i++) if (fn == F.post[i]) { ModClock m4(gModPost); OnPostRender(); if (i == 0 && parms && S && S->mode == MODE_STEREO) DrawEyeMarker(*(uint8_t**)parms); return; }
}

static volatile void* gRA; static volatile void* gRASelf;
typedef void(__fastcall* PIFn)(void*, void*, void*, void*);
static PIFn oPI;
static uint32_t gHudHides;
struct RaStat { void* ra; void* fn; void* self; uint32_t n; };
static RaStat gRaStats[64]; static volatile bool gMeasure = true;
static void NoteCall(void* ra, void* fn, void* self) {
  for (auto& r : gRaStats) { if (r.ra == ra) { r.n++; r.fn = fn; r.self = self; return; } if (!r.ra) { r.ra = ra; r.fn = fn; r.self = self; r.n = 1; return; } }
}
static void DumpRaStats() {
  Log("--- interpreter callers");
  for (auto& r : gRaStats) {
    if (!r.ra) break;
    void** vt = nullptr; Rd(r.self, vt); uint8_t* best = nullptr; int idx = -1;
    for (int i = 0; vt && i < 256; i++) { uint8_t* f = nullptr; if (!Rd(vt + i, f) || f < gModBase || f >= gModBase + gModSize) break; if (f <= (uint8_t*)r.ra && (!best || f > best)) { best = f; idx = i; } }
    Log("ra +0x%x n=%u slot %d dist 0x%x last fn %s", (int)((uint8_t*)r.ra - gModBase), r.n, idx, best ? (int)((uint8_t*)r.ra - best) : -1, ObjPath((uint8_t*)r.fn).c_str());
  }
}
static int oNode = -1;
static void __fastcall HkPI(void* self, void* edx, void* stack, void* result) {
  gModPICalls++; double tPI = Now();
  if (oNode < 0) { for (int k = 0; k <= 0x28; k += 4) { uint8_t* p = nullptr; Rd((uint8_t*)stack + k, p); if (p && Readable(p, 0x40) && ObjClass(p) == gFnClass) { oNode = k; break; } } }
  if (!gRA && oNode >= 0) {
    uint8_t* n = *(uint8_t**)((uint8_t*)stack + oNode);
    if (n == F.view) { gRASelf = self; gRA = __builtin_return_address(0); }
    for (int i = 0; i < F.postN; i++) if (n == F.post[i]) { gRASelf = self; gRA = __builtin_return_address(0); }
  }
  if (oNode >= 0 && gWantMode == MODE_SCREEN) CatchFrontEnd(self, *(uint8_t**)((uint8_t*)stack + oNode));
  if (oNode >= 0) { static ClassVerdict* cvW = new ClassVerdict(); static int loggedW; static uint8_t* doneW[96]; static int doneWN;
    uint8_t* fn = *(uint8_t**)((uint8_t*)stack + oNode);
    if (fn && loggedW < 80 && ClassMatters(*cvW, fn, [](const char* n) { char l[96]; int i = 0; for (; n[i] && i < 95; i++) l[i] = (char)tolower((unsigned char)n[i]); l[i] = 0;
          return strstr(l, "ledge") || strstr(l, "cover") || strstr(l, "wall") || strstr(l, "shimmy") || strstr(l, "travers") || strstr(l, "hug") || strstr(l, "narrow") || strstr(l, "squeeze") || strstr(l, "camera") && strstr(l, "mode"); })) {
      bool k = false; for (int i = 0; i < doneWN; i++) if (doneW[i] == fn) k = true;
      if (!k && doneWN < 96) { doneW[doneWN++] = fn; loggedW++; uint8_t* sk = ObjClass((uint8_t*)self); Log("wall call: %s on %s", ObjPath(fn).c_str(), sk ? ObjName(sk) : "?"); } } }
  if (oNode >= 0) { static uint8_t* cf[4]; static bool init; static int n;
    if (!init) { init = true; cf[0] = FindByPath("Function", "SPCamera.SPPlayerCameraManager.OnSetCameraMode"); cf[1] = FindByPath("Function", "SPCamera.SPPlayerCameraManager.OnSetDirectorCameraMode"); cf[2] = FindByPath("Function", "SPCamera.SPCameraTypeBase.SetCameraMode"); cf[3] = FindByPath("Function", "SPCamera.SPCameraTypeBase.ClearCameraMode"); }
    uint8_t* fn = *(uint8_t**)((uint8_t*)stack + oNode);
    if (fn && fn == cf[2]) { uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc); uint8_t* o = nullptr; if (loc) Rd(loc, o);
      if (o && Readable(o, 0x40) && ObjClass(o)) { bool dir = strstr(ObjName(ObjClass(o)), "Director") != nullptr; if (dir != gDirectorCam) Log("guided camera %s: floating screen %s", dir ? "on" : "off", dir ? "on" : "off"); gDirectorCam = dir; if (dir) gDirectorAt = GetTickCount(); } }
    if (fn && fn == cf[3] && gCinHold) { uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc); int nm = -1; if (loc) Rd(loc, nm);
      if (nm >= 0 && nm < gNames->num && !strcmp(NameStr(nm), "Cinematic")) { gCinHold = false; Log("cutscene: the game ended its film camera, back to 3D"); } }
    for (int q = 0; q < 4 && n < 150; q++) if (fn && fn == cf[q]) { n++; uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc); uint32_t a[3] = {}; if (loc) Rd(loc, a);
      uint8_t* o = (uint8_t*)(uintptr_t)a[0]; const char* what = o && Readable(o, 0x40) && ObjClass(o) ? ObjName(ObjClass(o)) : nullptr;
      Log("camera call %s: first value %s (%08x %08x %08x), view %s", ObjName(fn), what ? what : (a[0] < (uint32_t)gNames->num ? NameStr((int)a[0]) : "?"), a[0], a[1], a[2], gWantMode == MODE_STEREO ? "3D" : "screen"); } }
  if (gMeasure && oNode >= 0) NoteCall(__builtin_return_address(0), *(void**)((uint8_t*)stack + oNode), self);
  if (oNode >= 0 && gGameReady) { uint8_t* nd = *(uint8_t**)((uint8_t*)stack + oNode); if (std::binary_search(gMoveStart.begin(), gMoveStart.end(), nd)) NoteMove(self, true); else if (std::binary_search(gMoveEnd.begin(), gMoveEnd.end(), nd)) NoteMove(self, false); }
  if (F.takeDmg && oNode >= 0 && self == gLastPawn && *(uint8_t**)((uint8_t*)stack + oNode) == F.takeDmg) {
    uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc);
    if (loc) { int dmg = 0; uint8_t* by = nullptr, *dt = nullptr; Rd(loc, dmg); Rd(loc + 4, by); Rd(loc + 0x20, dt);
      const char* nm = (dt && Readable(dt, 0x40)) ? ObjName(dt) : ""; static int lg; if (lg++ < 10) Log("damage %d type %s by %p (player %p)", dmg, nm, by, gLastPC);
      if (strstr(nm, "CrossbowBolt") && by == gLastPC) { *(int*)loc = 0; float z[3] = {}; memcpy(loc + 0x14, z, 12); static int lc; if (lc++ < 5) Log("own crossbow blast: no damage"); } }
  }
  if (oNode >= 0 && gCamRotInFn && (int32_t)(gSnapPulseUntil - GetTickCount()) > 0 && *(uint8_t**)((uint8_t*)stack + oNode) == gCamRotInFn) {
    uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc); if (loc) { float* si = (float*)(loc + 8); static int lg; if (lg++ < 4) Log("snap turn: camera stick input %.2f %.2f", si[0], si[1]); si[0] *= gSnapBoost; } }
  if (oNode >= 0 && gPauseStartFn) { uint8_t* nd = *(uint8_t**)((uint8_t*)stack + oNode); if (nd == gPauseStartFn) { gPauseTopFn = nullptr; gPauseOnTop = true; gPauseMenuUp = true; gPauseObj = (uint8_t*)self; int ix = -1; Rd((uint8_t*)self + 0x1c, ix); gPauseObjIdx = ix; Log("pause menu up"); } else if (nd == gPauseCloseFn) { gPauseMenuUp = false; Log("pause menu closed"); } }
  if (oNode >= 0 && gSaveCpFn) { uint8_t* nd = *(uint8_t**)((uint8_t*)stack + oNode);
    if (nd == gStartCpLoadFn || nd == gClientLoadCpFn || nd == gLoadNamedFn || nd == gCpTravelFn) gPauseMenuUp = false;
  }
  if (oNode >= 0 && gOptTopFn) { uint8_t* nd = *(uint8_t**)((uint8_t*)stack + oNode);
    if (gPauseMenuUp && std::binary_search(gTopViewFns.begin(), gTopViewFns.end(), nd)) { if (!gPauseTopFn) { gPauseTopFn = nd; gPauseTopSelf = self; } bool on = nd == gPauseTopFn || self == gPauseTopSelf; if (on != gPauseOnTop) Log("pause menu: %s in front (%s)", on ? "main page" : "another page", ObjName(ObjOuter(nd))); gPauseOnTop = on; }
    static void* optSelf; if (std::binary_search(gTopViewFns.begin(), gTopViewFns.end(), nd)) { int v = nd == gOptTopFn ? 1 : nd == gOptCtrlTopFn ? 2 : 0;
      if (v) { if (v != gOptView) Log("options page in front: %d", v); gOptView = v; optSelf = self; } else if (self != optSelf && gOptView) { gOptView = 0; Log("options page left"); } }
    else if ((nd == gOptClosedFn || nd == gOptCtrlClosedFn) && self == optSelf && gOptView) { gOptView = 0; Log("options page closed"); } }
  gModPI += Now() - tPI;
  if (gStruggleMove && oNode >= 0 && !gChkAimFns.empty() && std::binary_search(gChkAimFns.begin(), gChkAimFns.end(), *(uint8_t**)((uint8_t*)stack + oNode))) { uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc);
    if (loc) { float bone[2] = {}, aimNow[2] = {}; if (Rd(loc + 0x60, bone) && Rd(loc + 0x54, aimNow) && (fabsf(bone[0]) > 1.f || fabsf(bone[1]) > 1.f)) { ((float*)(loc + 0x54))[0] = bone[0]; ((float*)(loc + 0x54))[1] = bone[1];
        static int lg; if (lg < 5 && (fabsf(aimNow[0] - bone[0]) > 20.f || fabsf(aimNow[1] - bone[1]) > 20.f)) { lg++; Log("knife aim: cross moved from %.0f %.0f onto the weak point %.0f %.0f", aimNow[0], aimNow[1], bone[0], bone[1]); } } } }
  oPI(self, edx, stack, result);
  ModClock mcPI(gModPI);
  if (oNode >= 0 && !gChkAimFns.empty() && std::binary_search(gChkAimFns.begin(), gChkAimFns.end(), *(uint8_t**)((uint8_t*)stack + oNode))) { uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc);
    if (loc) { float aim[2] = {}, bone[2] = {}, cen[2] = {}; Rd(loc + 0x54, aim); Rd(loc + 0x60, bone); Rd(loc + 0x84, cen);
      if (fabsf(cen[0]) < 1.f || fabsf(cen[1]) < 1.f) { cen[0] = gBigW ? gBigW * 0.5f : 1472.f; cen[1] = gBigSide ? gBigSide * 0.5f : 828.f; }
      { gStabDX = (bone[0] - aim[0]) / cen[0]; gStabDY = (bone[1] - aim[1]) / cen[1]; gStabAt = GetTickCount();
        static DWORD tl; static int n; if (GetTickCount() - tl > 500 && n < 3) { tl = GetTickCount(); n++; Log("knife aim: weak point %.0f %.0f, aim %.0f %.0f, centre %.0f %.0f", bone[0], bone[1], aim[0], aim[1], cen[0], cen[1]); } } }
    if (gStruggleMove && gAimRetMask && result) { uint32_t before = *(uint32_t*)result; *(uint32_t*)result |= gAimRetMask; static int lg; if (lg < 5 && !(before & gAimRetMask)) { lg++; Log("knife aim: out of range, counted as in range"); } } }
  if (oNode >= 0 && gPlayerInputFn && oATurn >= 0 && (int32_t)(gSnapPulseUntil - GetTickCount()) > 0 && *(uint8_t**)((uint8_t*)stack + oNode) == gPlayerInputFn) {
    float* at = (float*)((uint8_t*)self + oATurn); static int lg; if (lg++ < 4) Log("snap turn: aTurn %.1f", *at); *at *= gSnapBoost; }
  if (oNode >= 0 && F.showCursor && !gCursorBusy && *(uint8_t**)((uint8_t*)stack + oNode) == F.showCursor) { gCursorShows++; gCursorBusy = true; int a[1] = { 0 }; CallFn(self, F.showCursor, a); gCursorBusy = false; }
  if (oNode >= 0 && gFireLocGrenRot && gWantMode == MODE_STEREO && *(uint8_t**)((uint8_t*)stack + oNode) == gFireLocGrenRot) { uint8_t* own = ActorOwner((uint8_t*)self);
    static int lgO; if (lgO++ < 4) Log("grenade start with rotation: called on %s, owner %s", ObjName(ObjClass((uint8_t*)self)), own && ObjClass(own) ? ObjName(ObjClass(own)) : "none");
    bool mineG = own && (own == gLastPawn || own == gLastPC); if (!mineG && gLastPawn && oWeap >= 0) { uint8_t* w = nullptr; Rd(gLastPawn + oWeap, w); mineG = w && (uint8_t*)self == w; }
    if (!mineG && (uint8_t*)self == gLastPawn) mineG = true;
    if (mineG) { uint8_t* rec = nullptr; Rd((uint8_t*)stack + oNode + 20, rec);
      for (int k = 0; rec && k < 8; k++) { uint8_t* prop = nullptr; float* addr = nullptr; uint8_t* next = nullptr; Rd(rec, prop); Rd(rec + 4, addr); Rd(rec + 8, next);
        if (prop && addr && Readable(prop, 0x40) && !strcmp(ObjName(prop), "out_ProjLoc") && Readable((uint8_t*)addr, 12)) { float was[3]; memcpy(was, addr, 12); AimOrigin(addr); static int lg; if (lg++ < 4) Log("grenade start with rotation: %.0f %.0f %.0f moved to %.0f %.0f %.0f", was[0], was[1], was[2], addr[0], addr[1], addr[2]); break; }
        rec = next; } } }
  if (oNode >= 0 && gGrenVel && *(uint8_t**)((uint8_t*)stack + oNode) == gGrenVel) { uint8_t* loc = nullptr; Rd((uint8_t*)stack + oNode + 12, loc);
    if (loc) { static DWORD tl; static int n; if (GetTickCount() - tl > 400 && n < 40) { tl = GetTickCount(); n++; float* in = (float*)loc; float* r = (float*)(loc + 0x20); float xy = *(float*)(loc + 0x18);
        Log("grenade arc: from %.0f %.0f %.0f to %.0f %.0f %.0f, speed limit %.0f, result %.0f %.0f %.0f, laser end %.0f %.0f %.0f", in[0], in[1], in[2], in[3], in[4], in[5], xy, r[0], r[1], r[2], gLaserEnd.x, gLaserEnd.y, gLaserEnd.z); } } }
  if (oNode < 0 || !result || gWantMode != MODE_STEREO) return;
  uint8_t* fn = *(uint8_t**)((uint8_t*)stack + oNode);
  if (fn == gGrenWarnFn && gGrenWarnFn) { *(int*)result = 0; static int lg; if (lg++ < 2) Log("grenade warning symbol off in 3D"); }
  if ((fn == F.hideRet || fn == F.hideRetCover) && !gStruggleMove) {
    static DWORD hold; DWORD nowT = GetTickCount(); if (S && S->ammoMag >= 0) hold = nowT + 2000;
    if (S && (int32_t)(hold - nowT) > 0) { *(int*)result = fn == F.showCluster ? 0 : 1; gHudHides++; }
  }
  else if (fn == F.aim || fn == F.aimInv) { uint8_t* myWeapon = nullptr; if (gLastPawn && oWeap >= 0) Rd(gLastPawn + oWeap, myWeapon);
    if ((self == myWeapon && myWeapon) || (gLastPawn && ActorOwner((uint8_t*)self) == gLastPawn)) AimRotator((int*)result);
    else { static int lg; if (lg++ < 5) { uint8_t* k = ObjClass((uint8_t*)self); Log("aim of another weapon left to the game: %s", k ? ObjName(k) : "?"); } } }
  else if (fn == F.fireLoc || fn == F.trace || fn == F.traceSP || (fn == gFireLocLP && fn) || (fn == gTraceCover && fn) || fn == gViewLocFn[0] || fn == gViewLocFn[1] || fn == gMuzzleFn[0] || fn == gMuzzleFn[1]) {
    uint8_t* myWeapon = nullptr; if (gLastPawn && oWeap >= 0) Rd(gLastPawn + oWeap, myWeapon);
    bool mine = self == gLastPawn || (myWeapon && self == myWeapon);
    if (mine) { if (fn == gMuzzleFn[0] || fn == gMuzzleFn[1]) AimMuzzle((float*)result); else AimOrigin((float*)result); }
  }
  else if (fn && (fn == gFireLocGren || fn == gFireLocGrenRot || fn == gGrenPredict)) {
    uint8_t* own = ActorOwner((uint8_t*)self);
    static int lg[3]; int k = fn == gFireLocGren ? 0 : fn == gGrenPredict ? 1 : 2; if (lg[k]++ < 3) Log("grenade %s: owner is the player %d", k == 0 ? "start location" : k == 1 ? "predicted start for the arc preview" : "start location and rotation", (int)(own && own == gLastPawn));
    if (own && own == gLastPawn && (fn == gFireLocGren || fn == gGrenPredict)) AimOrigin((float*)result);
  }
  else if ((fn == F.fovPC || fn == F.fovCam) && HostLive()) { *(float*)result = gFovDeg; gFovCalls++; }
}

#include <dbghelp.h>
static void WriteCrashDump(EXCEPTION_POINTERS* e) {
  static LONG once; if (InterlockedExchange(&once, 1)) return;
  typedef BOOL(WINAPI* MDW)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
  HMODULE dh = LoadLibraryW(L"dbghelp.dll"); if (!dh) return; MDW mdw = (MDW)GetProcAddress(dh, "MiniDumpWriteDump"); if (!mdw) return;
  wchar_t dir[MAX_PATH] = {}; GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH); std::wstring d = std::wstring(dir) + L"\\LP3VR";
  { std::vector<std::wstring> old; WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((d + L"\\crash-*.dmp").c_str(), &fd); if (h != INVALID_HANDLE_VALUE) { do old.push_back(fd.cFileName); while (FindNextFileW(h, &fd)); FindClose(h); }
    std::sort(old.begin(), old.end()); for (size_t i = 0; i + 2 < old.size(); i++) DeleteFileW((d + L"\\" + old[i]).c_str()); }
  SYSTEMTIME st; GetLocalTime(&st); wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\crash-%04d%02d%02d-%02d%02d%02d.dmp", d.c_str(), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (f == INVALID_HANDLE_VALUE) return;
  MINIDUMP_EXCEPTION_INFORMATION mi{ GetCurrentThreadId(), e, FALSE };
  BOOL ok = mdw(GetCurrentProcess(), GetCurrentProcessId(), f, (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules), &mi, nullptr, nullptr);
  CloseHandle(f); Log("crash report %ls written: %d", wcsrchr(p, L'\\') + 1, ok);
}
static LONG CALLBACK NoteCrash(EXCEPTION_POINTERS* e) {
  static LONG seen; if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || InterlockedIncrement(&seen) > 6) return EXCEPTION_CONTINUE_SEARCH;
  uint8_t* ip = (uint8_t*)e->ExceptionRecord->ExceptionAddress; bool inGame = ip >= gModBase && ip < gModBase + gModSize;
  char calls[160] = {}; int len = 0, found = 0; uint8_t** sp = (uint8_t**)e->ContextRecord->Esp;
  for (int i = 0; i < 400 && found < 8; i++) { uint8_t* v = nullptr; if (!Rd(sp + i, v)) break; if (v >= gModBase && v < gModBase + gModSize) { len += sprintf(calls + len, " +0x%x", (int)(v - gModBase)); found++; } }
  char modName[64] = "none"; { HMODULE hm = nullptr; if (!inGame && ip && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)ip, &hm) && hm) { char full[MAX_PATH]; if (GetModuleFileNameA(hm, full, MAX_PATH)) { const char* b = strrchr(full, 0x5c); strncpy(modName, b ? b + 1 : full, 63); } } }
  Log("access fault at %s+0x%x, %s address %p, stack%s, module %s", inGame ? "game" : "other", (int)(inGame ? ip - gModBase : (intptr_t)ip), e->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading", (void*)e->ExceptionRecord->ExceptionInformation[1], calls, inGame ? "game" : modName);
  WriteCrashDump(e);
  return EXCEPTION_CONTINUE_SEARCH;
}
static bool InstallEngineHooks() {
  AddVectoredExceptionHandler(1, NoteCrash);
  uint8_t* cc = ObjClass(ObjClass(Obj(2000)));
  for (int i = 0; i < gObjects->num && !gFnClass; i++) { uint8_t* o = Obj(i); if (o && ObjClass(o) == cc && !strcmp(ObjName(o), "Function")) gFnClass = o; }
  F.view = FindByPath("Function", "Engine.PlayerController.GetPlayerViewPoint");
  F.fovPC = FindByPath("Function", "Engine.PlayerController.GetFOVAngle");
  F.fovCam = FindByPath("Function", "Engine.Camera.GetFOVAngle");
  F.aim = FindByPath("Function", "Engine.Weapon.GetAdjustedAim");
  F.aimInv = FindByPath("Function", "SPInventory.SPInventoryWeapon.GetAdjustedAim");
  F.fireLoc = FindByPath("Function", "Engine.Weapon.GetPhysicalFireStartLoc");
  gFireLocLP = FindByPath("Function", "LostPlanetGame.LPWeapon.GetPhysicalFireStartLoc"); gTraceCover = FindByPath("Function", "SPGameFramework.SPGFCoverPawn.GetWeaponStartTraceLocation");
  gFireLocGren = FindByPath("Function", "LostPlanetGame.LPWeaponGrenade.GetPhysicalFireStartLoc"); gFireLocGrenRot = FindByPath("Function", "LostPlanetGame.LPWeaponGrenade.GetPhysicalFireStartLocAndRotation"); gGrenPredict = FindByPath("Function", "LostPlanetGame.LPWeaponGrenade.PredictSpawnPointFromAnimName"); gGrenVel = FindByPath("Function", "LostPlanetGame.LPProj_Grenade.CalculateVelocityToHitPoint");
  oActorOwner = PropOff("ObjectProperty", "Engine.Actor.Owner");
  Log("grenade start functions: %p %p, owner at %d", gFireLocGren, gFireLocGrenRot, oActorOwner);
  Log("fire start overrides: weapon %p, cover pawn %p", gFireLocLP, gTraceCover);
  F.trace = FindByPath("Function", "Engine.Pawn.GetWeaponStartTraceLocation");
  F.traceSP = FindByPath("Function", "SPEngine.SPPawn.GetWeaponStartTraceLocation");
  F.firstPerson = FindByPath("Function", "SPCamera.SPPlayerCameraManager.IsCameraFirstPerson");
  F.setAbs = FindByPath("Function", "Engine.PrimitiveComponent.SetAbsolute");
  F.setTrans = FindByPath("Function", "Engine.PrimitiveComponent.SetTranslation");
  F.forceUpd = FindByPath("Function", "Engine.Actor.ForceUpdateComponents"); Log("weapon: ForceUpdateComponents %p", F.forceUpd);
  F.setRot = FindByPath("Function", "Engine.PrimitiveComponent.SetRotation");
  F.setNoSee = FindByPath("Function", "Engine.PrimitiveComponent.SetOwnerNoSee");
  F.socket = FindByPath("Function", "Engine.SkeletalMeshComponent.GetSocketWorldLocationAndRotation");
  F.setHidden = FindByPath("Function", "Engine.PrimitiveComponent.SetHidden");
  F.console = FindByPath("Function", "Engine.Actor.ConsoleCommand");
  F.hideBone = FindByPath("Function", "Engine.SkeletalMeshComponent.HideBoneByName");
  F.unhideBone = FindByPath("Function", "Engine.SkeletalMeshComponent.UnHideBoneByName");
  oForcedLod = PropOff("IntProperty", "Engine.SkeletalMeshComponent.ForcedLodModel");
  { uint8_t* bp = FindByPath("BoolProperty", "Engine.PrimitiveComponent.bForceMipStreaming"); if (bp) { Rd(bp + oPropOff, oMipFlags); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(bp + k, v); if (v && !(v & (v - 1))) { mMip = v; break; } } } Log("arms: texture flag at +0x%x mask 0x%x", oMipFlags, mMip); }
  F.boneNames = FindByPath("Function", "Engine.SkeletalMeshComponent.GetBoneNames");
  F.boneParent = FindByPath("Function", "Engine.SkeletalMeshComponent.GetParentBone");
  oL2W = PropOff("StructProperty", "Engine.PrimitiveComponent.LocalToWorld"); oSB = PropOff("ArrayProperty", "Engine.SkeletalMeshComponent.SpaceBases"); oMO = PropOff("StructProperty", "Engine.SkeletalMeshComponent.MeshObject");
  { int found = 0; for (int i = 0; i < gNames->num; i++) { const char* nm = NameStr(i); for (int k = 0; k < kHideBoneN; k++) if (!gHideBoneName[k] && !strcmp(nm, kHideBones[k])) { gHideBoneName[k] = i; found++; } } Log("arms: %d of %d bone names found", found, kHideBoneN); }
  for (int i = 0; i < gObjects->num; i++) { uint8_t* o = Obj(i); if (!o || ObjClass(o) != gFnClass) continue; const char* fnm = ObjName(o); if (!strcmp(fnm, "SpecialMoveStarted")) gMoveStart.push_back(o); else if (!strcmp(fnm, "SpecialMoveEnded")) gMoveEnd.push_back(o); }
  std::sort(gMoveStart.begin(), gMoveStart.end()); std::sort(gMoveEnd.begin(), gMoveEnd.end());
  gOptTopFn = FindByPath("Function", "LostPlanetGame.LPGFxFrontEnd_Options.OnTopMostView"); gOptCtrlTopFn = FindByPath("Function", "LostPlanetGame.LPGFxFrontEnd_OptionsControls.OnTopMostView");
  gOptClosedFn = FindByPath("Function", "LostPlanetGame.LPGFxFrontEnd_Options.OnViewClosed"); gOptCtrlClosedFn = FindByPath("Function", "LostPlanetGame.LPGFxFrontEnd_OptionsControls.OnViewClosed");
  for (int i = 0; i < gObjects->num; i++) { uint8_t* o = Obj(i); if (o && ObjClass(o) == gFnClass && !strcmp(ObjName(o), "OnTopMostView")) gTopViewFns.push_back(o); }
  std::sort(gTopViewFns.begin(), gTopViewFns.end());
  gCamRotInFn = FindByPath("Function", "SPCamera.SPPlayerCameraManager.SetCameraRotationInput"); gChkAimFn = FindByPath("Function", "LostPlanetGame.LPSP_StruggleAim.CheckAimingInRange");
  for (int i = 0; i < gObjects->num; i++) { uint8_t* o = Obj(i); if (o && ObjClass(o) == gFnClass && !strcmp(ObjName(o), "CheckAimingInRange")) gChkAimFns.push_back(o); }
  std::sort(gChkAimFns.begin(), gChkAimFns.end()); Log("knife aim: %d aim checks found", (int)gChkAimFns.size());
  if (uint8_t* rv = FindByPath("BoolProperty", "LostPlanetGame.LPSP_StruggleAim.CheckAimingInRange.ReturnValue")) { for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(rv + k, v); if (v && !(v & (v - 1))) { gAimRetMask = v; break; } } }
  Log("knife aim: answer of the check %s (mask 0x%x)", gAimRetMask ? "found, fights count as in range" : "not found, aim help only", gAimRetMask);
  gLoadNamedFn = FindByPath("Function", "SPEngine.SPPlayerController.LoadCheckpointNamed"); gCpTravelFn = FindByPath("Function", "SPEngine.SPPlayerController.StartCheckpointTravel");
  gPauseStartFn = FindByPath("Function", "LostPlanetGame.LPGFxMoviePlayerPauseMenu.Start"); gPauseCloseFn = FindByPath("Function", "LostPlanetGame.LPGFxMoviePlayerPauseMenu.PauseMenuClose");
  gSaveCpFn = FindByPath("Function", "SPEngine.SPPlayerController.SaveCheckpoint"); gSaveCpWorkFn = FindByPath("Function", "SPEngine.SPPlayerController.SaveCheckpointWorker"); gClientLoadCpFn = FindByPath("Function", "SPEngine.SPPlayerController.ClientLoadCheckpoint"); gStartCpLoadFn = FindByPath("Function", "SPEngine.SPPlayerController.StartCheckpointLoad");
  Log("save test: functions %p %p %p %p", gSaveCpFn, gSaveCpWorkFn, gClientLoadCpFn, gStartCpLoadFn); gPlayerInputFn = FindByPath("Function", "LostPlanetGame.LPPlayerInput.PlayerInput"); if (!gPlayerInputFn) gPlayerInputFn = FindByPath("Function", "Engine.PlayerInput.PlayerInput"); oATurn = PropOff("FloatProperty", "Engine.PlayerInput.aTurn"); oPCam = PropOff("ObjectProperty", "Engine.PlayerController.PlayerCamera"); oCamType = PropOff("ObjectProperty", "SPCamera.SPPlayerCameraManager.CurrentCamType"); oCamMode = PropOff("ObjectProperty", "SPCamera.SPCameraTypeBase.CurrentCamMode"); oRotFromInput = PropOff("StructProperty", "SPCamera.SPCameraModeAimControl.RotationFromInput");
  Log("snap turn: player input %p, aTurn +0x%x, camera +0x%x +0x%x +0x%x +0x%x", gPlayerInputFn, oATurn, oPCam, oCamType, oCamMode, oRotFromInput);
  Log("options pages: %p %p, %d menu pages, camera stick input %p", gOptTopFn, gOptCtrlTopFn, (int)gTopViewFns.size(), gCamRotInFn); SnapLoad(); RefreshLoad();
  oMoveOwner = PropOff("ObjectProperty", "GameFramework.GameSpecialMove.PawnOwner"); oRotation = PropOff("StructProperty", "Engine.Actor.Rotation"); oPlayerInput = PropOff("ObjectProperty", "Engine.PlayerController.PlayerInput");
  { uint8_t* hp = FindByPath("BoolProperty", "Engine.PrimitiveComponent.HiddenGame"); if (hp) { Rd(hp + oPropOff, oHiddenGame); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(hp + k, v); if (v && !(v & (v - 1))) { mHiddenGame = v; break; } } } Log("hidden flag +0x%x mask 0x%x", oHiddenGame, mHiddenGame); }
  { uint8_t* bp = FindByPath("BoolProperty", "Engine.PlayerInput.bUsingGamepad"); if (bp) { Rd(bp + oPropOff, oUsingPad); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(bp + k, v); if (v && !(v & (v - 1))) { mUsingPad = v; break; } } } }
  oIgnoreLook = PropOff("ByteProperty", "Engine.PlayerController.bIgnoreLookInput");
  gSetViewportFn = FindByPath("Function", "GFxUI.GFxMoviePlayer.SetViewport");
  gGfxGetFloat = FindByPath("Function", "GFxUI.GFxObject.GetFloat"); gGfxGetObject = FindByPath("Function", "GFxUI.GFxObject.GetObject"); gGfxSetFloat = FindByPath("Function", "GFxUI.GFxObject.SetFloat");
  oMusicMC = PropOff("ObjectProperty", "LostPlanetGame.LPGFxUIElementMusicPlayer.MusicClusterMC"); oRigMusicMC = PropOff("ObjectProperty", "LostPlanetGame.LPGFxUIElementMusicPlayer.RigMusicClusterMC"); oMapRoot = PropOff("ObjectProperty", "LostPlanetGame.LPGFxUIElementMinimap.MinimapRoot");
  { uint8_t* bp = FindByPath("BoolProperty", "GFxUI.GFxMoviePlayer.bMovieIsOpen"); if (bp) { Rd(bp + oPropOff, oMovieOpen); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t mv = 0; Rd(bp + k, mv); if (mv && !(mv & (mv - 1))) { mMovieOpen = mv; break; } } } Log("movie open flag at +0x%x mask 0x%x", oMovieOpen, mMovieOpen); }
  { uint8_t* bp = FindByPath("BoolProperty", "GFxUI.GFxMoviePlayer.bCaptureInput"); int off = -1; if (bp) { Rd(bp + oPropOff, off); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t mv = 0; Rd(bp + k, mv); if (mv && !(mv & (mv - 1))) { mCaptureInput = mv; break; } } } Log("capture input flag at +0x%x mask 0x%x", off, mCaptureInput); }
  oGrappleTarget = PropOff("ObjectProperty", "LostPlanetGame.LPPlayerController.GrappleHookCurrentTarget");
  { uint8_t* bp = FindByPath("BoolProperty", "Engine.ActorComponent.bAttached"); if (bp) { Rd(bp + oPropOff, oAttachedFlag); for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t mv = 0; Rd(bp + k, mv); if (mv && !(mv & (mv - 1))) { mAttachedFlag = mv; break; } } } Log("attached flag at +0x%x mask 0x%x", oAttachedFlag, mAttachedFlag); }
  oAttachArr = PropOff("ArrayProperty", "Engine.SkeletalMeshComponent.Attachments"); oCompOwner = PropOff("ObjectProperty", "Engine.ActorComponent.Owner");
  for (int i = 0; i < gNames->num && !gHeadName; i++) if (!strcmp(NameStr(i), "JO_head")) gHeadName = i;
  gSetPadFn = FindByPath("Function", "SPEngine.SPPlayerInput.SetUsingGamepad"); gSetLodFn = FindByPath("Function", "Engine.ParticleSystemComponent.SetLODLevel");
  Log("special moves: %d start and %d end functions, pad flag at +0x%x mask 0x%x", (int)gMoveStart.size(), (int)gMoveEnd.size(), oUsingPad, mUsingPad);
  F.showCursor = FindByPath("Function", "LostPlanetGame.LPGFxMoviePlayerFrontEndManager.ASShowCursor");
  if (F.showCursor) { for (int k = 0x30; k <= 0xa0; k += 4) { uint8_t* dp = nullptr; int num = 0, mx = 0; Rd(F.showCursor + k, dp); Rd(F.showCursor + k + 4, num); Rd(F.showCursor + k + 8, mx);
      if (dp && num >= 4 && num <= 512 && mx >= num && Readable(dp, num)) { char hx[3 * 96 + 1] = {}, as[97] = {}; int m = num < 96 ? num : 96; for (int q = 0; q < m; q++) { sprintf(hx + q * 3, "%02x ", dp[q]); as[q] = (dp[q] >= 32 && dp[q] < 127) ? (char)dp[q] : '.'; }
        Log("menu cursor code +0x%x (%d bytes): %s| %s", k, num, hx, as); } } }
  { uint8_t* fe = FindByPath("Class", "LostPlanetGame.LPGFxMoviePlayerFrontEndManager"), *pm = FindByPath("Class", "LostPlanetGame.LPGFxMoviePlayerPauseMenu"); int hit = -1;
    if (fe && pm) for (int k = 0x20; k <= 0x80; k += 4) { uint8_t* s = nullptr; Rd(pm + k, s); if (s == fe) { hit = k; break; } }
    Log("menu cursor: pause menu class %p, front end class %p, front end as its parent at +0x%x", pm, fe, hit); }
  (void)DumpMenuSwfs;
  oBlurAmt = PropOff("FloatProperty", "Engine.DOFBloomMotionBlurEffect.MotionBlurAmount"); oAoQuality = PropOff("ByteProperty", "Engine.AmbientOcclusionEffect.OcclusionQuality");
  F.takeDmg = FindByPath("Function", "LostPlanetGame.LPPlayerPawn.TakeDamage");
  F.ftTouch = FindByPath("Function", "LostPlanetGame.LPFastTravelVolume.Touch"); F.ftUnTouch = FindByPath("Function", "LostPlanetGame.LPFastTravelVolume.UnTouch");
  oSnowTpl = PropOff("ObjectProperty", "Engine.ParticleSystemComponent.Template");
  F.hideCross = FindByPath("Function", "LostPlanetGame.LPHUD.HideCrosshair"); oHUD = PropOff("ObjectProperty", "Engine.PlayerController.myHUD");
  F.hideRet = FindByPath("Function", "LostPlanetGame.LPPlayerController.ShouldHideReticle");
  gGrenWarnFn = FindByPath("Function", "LostPlanetGame.LPHUD.ShouldShowGrenadeWarnings"); Log("grenade warning check %p", gGrenWarnFn);
  F.hideRetCover = FindByPath("Function", "LostPlanetGame.LPPlayerController.PlayerTakingCover.ShouldHideReticle");
  F.showCluster = FindByPath("Function", "LostPlanetGame.LPHUD.ShouldDisplayWeaponInfoCluster");
  F.trace2 = FindByPath("Function", "Engine.Actor.Trace");
  gViewLocFn[0] = FindByPath("Function", "Engine.Pawn.GetPawnViewLocation"); gViewLocFn[1] = FindByPath("Function", "SPEngine.SPPawn.GetPawnViewLocation");
  gSubFn[0] = FindByPath("Function", "Engine.GameViewportClient.GetSubtitleRegion"); gSubFn[1] = FindByPath("Function", "SPEngine.SPGameViewportClient.GetSubtitleRegion");
  gMuzzleFn[0] = FindByPath("Function", "Engine.Weapon.GetMuzzleLoc"); gMuzzleFn[1] = FindByPath("Function", "SPInventory.SPInventoryWeapon.GetMuzzleLoc");
  Log("aim functions: view location %p %p, muzzle %p %p", gViewLocFn[0], gViewLocFn[1], gMuzzleFn[0], gMuzzleFn[1]);
  for (int i = 0; i < gObjects->num && F.tickN < 8; i++) {
    uint8_t* o = Obj(i); if (!o || ObjClass(o) != gFnClass || strcmp(ObjName(o), "PlayerTick")) continue;
    std::string pth = ObjPath(o); if (pth.find("DebugCamera") != std::string::npos) continue;
    F.ticks[F.tickN++] = o; Log("tick marker: %s", pth.c_str());
  }
  oAmmoMag = PropOff("IntProperty", "SPInventory.SPInventoryWeapon.AmmoLeftInMagazine"); oAmmoTotal = PropOff("IntProperty", "SPInventory.SPInventoryWeapon.AmmoLeftForWeapon");
  Log("crosshair functions: cursor %p hide %p cover %p cluster %p trace %p", F.showCursor, F.hideRet, F.hideRetCover, F.showCluster, F.trace2);
  oSkelAsset = PropOff("ObjectProperty", "Engine.SkeletalMeshComponent.SkeletalMesh");
  oStatAsset = PropOff("ObjectProperty", "Engine.StaticMeshComponent.StaticMesh");
  oVT = PropOff("ObjectProperty", "Engine.PlayerController.ViewTarget");
  oAll = PropOff("ArrayProperty", "Engine.Actor.AllComponents");
  oMuzSock = PropOff("NameProperty", "SPInventory.SPInventoryWeapon.MuzzleFlashSocketName");
  for (int i = 0; i < gObjects->num && F.postN < 16; i++) {
    uint8_t* o = Obj(i); if (!o || ObjClass(o) != gFnClass || strcmp(ObjName(o), "PostRender")) continue;
    const char* on = ObjName(ObjOuter(o));
    if (strstr(on, "ViewportClient") || strstr(on, "HUD")) { F.post[F.postN++] = o; Log("frame marker: %s", ObjPath(o).c_str()); }
  }
  Log("functions: view %p fov %p/%p aim %p/%p fireLoc %p trace %p/%p fp %p abs %p trans %p rot %p nosee %p", F.view, F.fovPC, F.fovCam, F.aim, F.aimInv, F.fireLoc, F.trace, F.traceSP, F.firstPerson, F.setAbs, F.setTrans, F.setRot, F.setNoSee);
  oPawn = PropOff("ObjectProperty", "Engine.Controller.Pawn");
  oLoc = PropOff("StructProperty", "Engine.Actor.Location");
  oEye = PropOff("FloatProperty", "Engine.Pawn.EyeHeight");
  oWI = PropOff("ObjectProperty", "Engine.Actor.WorldInfo");
  oPauser = PropOff("ObjectProperty", "Engine.WorldInfo.Pauser");
  oCam = PropOff("ObjectProperty", "Engine.PlayerController.PlayerCamera");
  oWeap = PropOff("ObjectProperty", "Engine.Pawn.Weapon");
  oWMesh = PropOff("ComponentProperty", "Engine.Weapon.Mesh");
  oMesh = PropOff("ComponentProperty", "Engine.Pawn.Mesh");
  oCin = PropOff("BoolProperty", "Engine.PlayerController.bCinematicMode");
  if (uint8_t* cp = FindByPath("BoolProperty", "Engine.PlayerController.bCinematicMode")) {
    for (int k = oPropOff + 4; k < oPropOff + 0x20; k += 4) { uint32_t v = 0; Rd(cp + k, v); if (v && !(v & (v - 1))) { cinMask = v; Log("bCinematicMode mask 0x%x at +0x%x", v, k); break; } }
  }
  for (int t = 0; t < 10 && (oPawn < 0 || oLoc < 0); t++) {
    Sleep(300);
    if (oPawn < 0) oPawn = PropOff("ObjectProperty", "Engine.Controller.Pawn");
    if (oLoc < 0) oLoc = PropOff("StructProperty", "Engine.Actor.Location");
  }
  if (oPawn < 0 && oLoc == 0x54 && oWeap == 0x408 && oCam == 0x398) { oPawn = 0x20c; Log("Controller.Pawn not found by name: offset 0x20c of this game build used"); }
  if (!F.view || !F.postN || oPawn < 0 || oLoc < 0) { Log("missing essentials (view %d, frame markers %d, pawn 0x%x, location 0x%x): staying on the floating screen", F.view != nullptr, F.postN, oPawn, oLoc); return false; }

  oFunc = -1;
  for (int k = 0x60; k <= 0xD0; k += 4) {
    uintptr_t a = 0, b = 0, c = 0; Rd(F.view + k, a); Rd(F.post[0] + k, b); if (F.setTrans) Rd(F.setTrans + k, c);
    auto inMod = [](uintptr_t v) { return v >= (uintptr_t)gModBase && v < (uintptr_t)gModBase + gModSize; };
    if (a == b && inMod(a) && inMod(c) && a != c) { oFunc = k; Log("UFunction.Func is +0x%x, interpreter +0x%x", k, (int)(a - (uintptr_t)gModBase)); break; }
  }
  if (oFunc < 0) { Log("Func field not identified: staying on the floating screen"); return false; }
  uintptr_t pi = 0; Rd(F.view + oFunc, pi);
  if (pi < (uintptr_t)gModBase || pi >= (uintptr_t)gModBase + gModSize) { Log("ProcessInternal not in the game module: staying on the floating screen"); return false; }
  if (MH_CreateHook((void*)pi, (void*)HkPI, (void**)&oPI) != MH_OK || MH_EnableHook((void*)pi) != MH_OK) { Log("ProcessInternal hook failed"); return false; }
  Log("ProcessInternal hooked at +0x%x", (int)(pi - (uintptr_t)gModBase));
  uint8_t* best = nullptr; int bestIdx = -1; uint8_t* ra = nullptr;
  for (DWORD w = 250;; w += 250) {
    Sleep(250);
    if (w % 15000 == 0) { Log("node +0x%x", oNode); DumpRaStats(); }
    if (!gRA) continue;
    ra = (uint8_t*)gRA; void** vt = nullptr; Rd((void*)gRASelf, vt); best = nullptr; bestIdx = -1;
    for (int i = 0; vt && i < 256; i++) { uint8_t* f = nullptr; if (!Rd(vt + i, f) || f < gModBase || f >= gModBase + gModSize) break; if (f <= ra && (!best || f > best)) { best = f; bestIdx = i; } }
    if (best && ra - best <= 0x800) break;
    gRA = nullptr;
  }
  Log("return address +0x%x, ProcessEvent slot %d at +0x%x (distance 0x%x), FFrame.Node +0x%x", (int)(ra - gModBase), bestIdx, (int)(best - gModBase), (int)(ra - best), oNode);
  DumpRaStats();
  gMeasure = false;
  if (MH_CreateHook(best, (void*)HkPE, (void**)&oPE) != MH_OK || MH_EnableHook(best) != MH_OK) { Log("ProcessEvent hook failed"); return false; }
  gGameReady = true;
  InstallTwoEyes();
  Log("engine hooks live");
  return true;
}

static volatile uint32_t gSynthBtn; static volatile DWORD gSynthUntil; static volatile float gSynthLX, gSynthLY, gSynthRX, gSynthRY, gSynthLT, gSynthRT; static volatile bool gSynthOn;
static int gTrimTmpY, gTrimTmpR;
static volatile float gTestPtrU, gTestPtrV; static volatile DWORD gTestPtrUntil, gTestClickUntil;
static void TestCommands() {
  std::wstring path = InDir(L"lp3vr-cmd.txt");
  FILE* f = _wfopen(path.c_str(), L"r");
  if (!f) return;
  char l[128];
  while (fgets(l, sizeof l, f)) {
    char c[32] = {}, a[32] = {}; int ms = 200; float x = 0, y = 0;
    if (sscanf(l, "press %31s %d", a, &ms) >= 1) {
      uint32_t b = 0;
      if (!strcmp(a, "A")) b = XINPUT_GAMEPAD_A; else if (!strcmp(a, "B")) b = XINPUT_GAMEPAD_B; else if (!strcmp(a, "X")) b = XINPUT_GAMEPAD_X; else if (!strcmp(a, "Y")) b = XINPUT_GAMEPAD_Y;
      else if (!strcmp(a, "START")) b = XINPUT_GAMEPAD_START; else if (!strcmp(a, "BACK")) b = XINPUT_GAMEPAD_BACK; else if (!strcmp(a, "UP")) b = XINPUT_GAMEPAD_DPAD_UP; else if (!strcmp(a, "DOWN")) b = XINPUT_GAMEPAD_DPAD_DOWN;
      else if (!strcmp(a, "LEFT")) b = XINPUT_GAMEPAD_DPAD_LEFT; else if (!strcmp(a, "RIGHT")) b = XINPUT_GAMEPAD_DPAD_RIGHT;
      gSynthBtn = b; gSynthUntil = GetTickCount() + ms; gSynthOn = true; Log("test: press %s %d ms", a, ms);
    } else if (!strncmp(l, "console ", 8)) { int k = 0; for (const char* s = l + 8; *s && *s != 13 && *s != 10 && k < 95; s++) gConsoleBuf[k++] = (wchar_t)*s; gConsoleBuf[k] = 0; gConsolePend = true;
    } else if (sscanf(l, "stick %f %f %d", &x, &y, &ms) == 3) { gSynthLX = x; gSynthLY = y; gSynthUntil = GetTickCount() + ms; gSynthOn = true; Log("test: left stick %.2f %.2f", x, y); }
    else if (sscanf(l, "look %f %f %d", &x, &y, &ms) == 3) { gSynthRX = x; gSynthRY = y; gSynthUntil = GetTickCount() + ms; gSynthOn = true; Log("test: right stick %.2f %.2f", x, y); }
    else if (sscanf(l, "fire %d", &ms) == 1) { gSynthRT = 1; gSynthUntil = GetTickCount() + ms; gSynthOn = true; Log("test: fire %d ms", ms); }
    else if (sscanf(l, "wtrim %d %d %d", &ms, &gTrimTmpY, &gTrimTmpR) == 3) { gTrimP = ms; gTrimY = gTrimTmpY; gTrimR = gTrimTmpR; Log("test: weapon trim %d %d %d", ms, gTrimTmpY, gTrimTmpR); }
    else if (sscanf(l, "crop %d", &ms) == 1) { gCropEnabled = ms != 0; Log("test: side crop %d", ms); }
    else if (!strncmp(l, "snap", 4)) { gSnapFrame = true; Log("test: snap"); }
    else if (sscanf(l, "musicsize %f", &x) == 1) { gMusicScale = x; Log("test: music player at %.2f", x); }
    else if (sscanf(l, "rigmusic %f %f", &x, &y) == 2) { gRigMusicX = x; gRigMusicY = y; Log("test: Rig music player at %.0f %.0f", x, y); }
    else if (sscanf(l, "musicpos %f %f", &x, &y) == 2) { gMusicDX = x; gMusicDY = y; Log("test: music player %.0f %.0f from the radar", x, y); }
    else if (!strncmp(l, "gpu ", 4)) { gGpuWant = atoi(l + 4) != 0; Log("test: hand-off on the graphics card %d", (int)gGpuWant); }
    else if (sscanf(l, "xh %f %f", &x, &y) == 2) { if (S) { S->xhLower = x; S->xhScale = y; } Log("test: crosshair lower %.4f scale %.2f", x, y); }
    else if (sscanf(l, "turn %f", &x) == 1) { gTurnScale = x; Log("test: turn speed %.2f", x); }
    else if (sscanf(l, "savecp %d", &ms) == 1) { gPendSaveSlot = ms; Log("test: checkpoint save into slot %d requested", ms); }
    else if (sscanf(l, "snapboost %f", &x) == 1) { gSnapBoost = x; Log("test: snap turn camera input x%.1f", x); }
    else if (sscanf(l, "sharpen %f", &x) == 1) { if (S) S->sharpen = x; Log("test: sharpen %.2f", x); }
    else if (sscanf(l, "walkshare %d", &ms) == 1) { if (S) S->walkShare = ms; Log("test: walking shares image %d", ms); }
    else if (sscanf(l, "latch %d", &ms) == 1) { gLatchPose = ms != 0; Log("test: one pose per frame %d", ms); }
    else if (sscanf(l, "outside %f %f", &x, &y) == 2) { gOutsideIn = (int)x; gOutsideOut = (int)y; Log("test: outside view %d ms in, %d ms out", gOutsideIn, gOutsideOut); }
    else if (sscanf(l, "rigview %f %f", &x, &y) == 2) { gRigForward = x; gRigUp = y; Log("test: Rig view forward %.0f, up %.0f", x, y); }
    else if (sscanf(l, "snowdist %f", &x) == 1) { gSnowDist = x; Log("test: snow effect %.0f in front", x); }
    else if (sscanf(l, "screensharpen %f", &x) == 1) { if (S) S->screenSharpen = x; Log("test: screen sharpening %.2f", x); }
    else if (sscanf(l, "musicmove %d", &ms) == 1) { gMusicMove = ms != 0; Log("test: music player moved %d", ms); }
    else if (sscanf(l, "fsr %d", &ms) == 1) { if (S) S->eyeFsr = ms; Log("test: eye FSR %d", ms); }
    else if (sscanf(l, "rigpitch %f", &x) == 1) { gRigPitchGain = x; Log("test: Rig pitch follows the head, gain %.3f", x); }
    else if (sscanf(l, "hud %f %f %f", &x, &y, &gHudShiftY) >= 1) { gHudScale = x; gHudShiftX = y; Log("test: displays at %.2f of the picture, moved %.2f %.2f", x, y, gHudShiftY); }
    else if (sscanf(l, "eyeabove %f", &x) == 1) { gEyeAboveHead = x; Log("test: eyes %.0f above the head bone", x); }
    else if (sscanf(l, "snowlod %d", &ms) == 1) { gSnowLod = ms; Log("test: snow detail level %d", ms); }
    else if (!strncmp(l, "fxlist", 6)) { ListEffects(); }
    else if (sscanf(l, "move %31s %d", a, &ms) == 2) { if (!strcmp(a, "repair")) gRepairMove = ms != 0; else if (!strcmp(a, "struggle")) gStruggleMove = ms != 0; Log("test: move %s %d", a, ms); }
    else if (sscanf(l, "headback %f", &x) == 1) { gHeadBack = x; Log("test: head back %.1f", x); }
    else if (sscanf(l, "torso %f %f", &x, &y) == 2) { gTorsoBack = x; gTorsoDown = y; Log("test: neck %.1f back, %.1f down", x, y); }
    else if (sscanf(l, "strafe %f", &x) == 1) { if (S) S->monoStrafe = x; Log("test: both eyes newest when strafing above %.2f", x); }
    else if (sscanf(l, "mono %f", &x) == 1) { if (S) S->monoTurnDeg = x; Log("test: both eyes newest image above %.0f deg/s", x); }
    else if (sscanf(l, "yawpred %f", &x) == 1) { if (S) S->yawPred = x; Log("test: turn prediction %.1f", x); }
    else if (sscanf(l, "yawcomp %f", &x) == 1) { if (S) S->yawComp = x; Log("test: turn compensation %.1f", x); }
    else if (!strncmp(l, "sweep", 5)) { gSweepStep = 0; gSweepFrame = 0; gSweep = true; Log("test: sweep start"); }
    else if (sscanf(l, "ptrclick %f %f %d", &x, &y, &ms) == 3) { gTestPtrU = x; gTestPtrV = y; gTestClickUntil = GetTickCount() + 250; gTestPtrUntil = GetTickCount() + ms; Log("test: pointer click %.2f %.2f", x, y); }
    else if (sscanf(l, "ptr %f %f %d", &x, &y, &ms) == 3) { gTestPtrU = x; gTestPtrV = y; gTestClickUntil = 0; gTestPtrUntil = GetTickCount() + ms; Log("test: pointer %.2f %.2f", x, y); }
    else if (sscanf(l, "screen %d", &ms) == 1) { gForceScreen = ms != 0; Log("test: force screen %d", ms); }
    (void)c;
  }
  fclose(f);
  DeleteFileW(path.c_str());
}

