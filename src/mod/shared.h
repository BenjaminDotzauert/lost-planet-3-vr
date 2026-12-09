// Lost Planet 3 VR - shared memory layout between game layer and host.
#pragma once
#include <stdint.h>

#define LP3VR_MAP_NAME L"Local\\LP3VR_SHARED_v20"
#define LP3VR_MAGIC 0x33505652u
#define LP3VR_MAXW 3200u
#define LP3VR_MAXH 2880u
#define LP3VR_FLATMAX 3200u
#define LP3VR_SLOTS 3u
#define LP3VR_PIXEL_OFFSET 65536u
#define LP3VR_FRAME_EVENT L"Local\\LP3VR_FRAME_v1"
#define LP3VR_MAP_SIZE (LP3VR_PIXEL_OFFSET + 2u * LP3VR_SLOTS * LP3VR_MAXW * LP3VR_MAXH * 4u)

struct VrPose { float px, py, pz, qx, qy, qz, qw; };
struct VrFov { float l, r, u, d; };

struct FrameMeta {
  uint32_t seq, w, h, flat;
  VrPose pose;
  VrFov src;
  int32_t yaw;
  uint32_t gpu;
  uint32_t us;
  uint32_t step;
};

enum : uint32_t { MODE_GRID = 0, MODE_STEREO = 1, MODE_SCREEN = 2 };
enum : uint32_t {
  BTN_A = 1, BTN_B = 2, BTN_X = 4, BTN_Y = 8, BTN_MENU = 16, BTN_LSTICK = 32, BTN_RSTICK = 64
};

struct Shared {
  uint32_t magic, hostPid, gamePid, hostBeat;
  uint32_t sessionState;
  uint32_t mode;
  uint32_t poseSeq;
  uint32_t xrFrames;
  VrPose head, view[2];
  VrPose headRel, viewRel[2];
  VrFov fov[2];
  VrPose aimRel[2], gripRel[2], aimRaw[2];
  uint32_t ctrlValid[2];
  float stick[2][2], trigger[2], squeeze[2];
  uint32_t buttons;
  uint32_t recenterCount;
  uint32_t recenterReq;
  float ptrU, ptrV;
  uint32_t ptrHit;
  float rumble[2];
  float laserDist;
  int32_t ammoMag, ammoTotal;
  int32_t gameYaw;
  float yawComp;
  uint32_t gameYawUs;
  float monoTurnDeg;
  uint32_t walkShare;
  uint32_t wantEye;
  float sharpen;
  float monoBlend;
  uint32_t eyeFsr;
  float screenSharpen;
  float monoStrafe;
  float yawPred;
  float xhLower, xhScale;
  uint32_t latest[2], reading[2];
  FrameMeta meta[2][LP3VR_SLOTS];
  uint32_t gpuHandle[2][LP3VR_SLOTS];
  uint32_t gpuGen;
  uint32_t gpuFail;
  uint32_t snapCount;
  uint32_t snapHoldUntil;
  uint32_t refreshWant;
  uint32_t refreshCount;
  float refreshRates[8];
  float refreshNow;
  uint32_t inRig;
  uint32_t syncEyes;
  uint32_t pairSlot[2], pairStep;
  uint32_t pairBegun;
  uint32_t pairSlotOld[2], pairStepOld;
  uint32_t pairTaken;
};

static_assert(sizeof(Shared) < LP3VR_PIXEL_OFFSET, "header too large");

#ifdef _WINDOWS_
static inline bool SettingsPaths(wchar_t* ini, wchar_t* saved, wchar_t* engine = nullptr, wchar_t* engineSaved = nullptr) {
  typedef HRESULT(WINAPI* SHGF)(HWND, int, HANDLE, DWORD, LPWSTR);
  HMODULE sh = LoadLibraryW(L"shell32.dll"); if (!sh) return false;
  SHGF fn = (SHGF)GetProcAddress(sh, "SHGetFolderPathW"); wchar_t docs[MAX_PATH], la[MAX_PATH];
  if (!fn || FAILED(fn(nullptr, 0x0005 , nullptr, 0, docs))) return false;
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH); if (!n || n >= MAX_PATH) return false;
  swprintf(ini, MAX_PATH, L"%s\\My Games\\LostPlanetGame\\LostPlanetGame\\Config\\LostPlanetSystemSettings.ini", docs);
  swprintf(saved, MAX_PATH, L"%s\\LP3VR\\systemsettings.original.ini", la);
  if (engine) swprintf(engine, MAX_PATH, L"%s\\My Games\\LostPlanetGame\\LostPlanetGame\\Config\\LostPlanetEngine.ini", docs);
  if (engineSaved) swprintf(engineSaved, MAX_PATH, L"%s\\LP3VR\\engine.original.ini", la);
  return true;
}
#endif

static inline uint8_t* FramePixels(void* base, uint32_t eye, uint32_t slot) {
  return (uint8_t*)base + LP3VR_PIXEL_OFFSET +
         (size_t)(eye * LP3VR_SLOTS + slot) * LP3VR_MAXW * LP3VR_MAXH * 4u;
}

