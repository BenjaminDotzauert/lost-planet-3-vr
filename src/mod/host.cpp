// Lost Planet 3 VR - OpenXR host (64-bit): shows the game's frames in the headset and reads the controllers.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <ctype.h>
#include <vector>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "shared.h"

static FILE* gLog;
static void Log(const char* f, ...) {
  va_list a; va_start(a, f);
  SYSTEMTIME t; GetLocalTime(&t);
  if (gLog) { fprintf(gLog, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds); vfprintf(gLog, f, a); fputc('\n', gLog); fflush(gLog); }
  va_end(a);
}
#define XRC(x) do { XrResult r_ = (x); if (XR_FAILED(r_)) { Log("FAIL %s -> %d", #x, (int)r_); return false; } } while (0)

static const char* kShader = R"HLSL(
cbuffer C : register(b0) {
  float4 eyeTan;
  float4 srcTan;
  float4 eyeQ, eyeP;
  float4 scrC, scrX, scrY;
  float4 ptrO, ptrD;
  float4 misc;
  float4 cursor;
  float4 xhair;
  float4 xh2;
  float4 xh3;
  float4 xh4;
};
float seg(float2 p, int d) {
  static const int mask[10] = { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111 };
  int m = mask[d]; float k = 0.15;
  if ((m & 1) && p.y > 1 - k) return 1;
  if ((m & 8) && p.y < k) return 1;
  if ((m & 64) && abs(p.y - 0.5) < k / 2) return 1;
  if ((m & 32) && p.x < k && p.y > 0.5) return 1;
  if ((m & 2) && p.x > 1 - k && p.y > 0.5) return 1;
  if ((m & 16) && p.x < k && p.y < 0.5) return 1;
  if ((m & 4) && p.x > 1 - k && p.y < 0.5) return 1;
  return 0;
}
float seg2(float2 p, float2 a, float2 b) { float2 pa = p - a, ba = b - a; return length(pa - ba * saturate(dot(pa, ba) / dot(ba, ba))); }
float hash21(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float vnoise(float2 p) { float2 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);
  return lerp(lerp(hash21(i), hash21(i + float2(1, 0)), f.x), lerp(hash21(i + float2(0, 1)), hash21(i + float2(1, 1)), f.x), f.y); }
float fbm(float2 p) { return 0.5 * vnoise(p) + 0.3 * vnoise(p * 2.03 + 17.1) + 0.2 * vnoise(p * 4.1 + 41.7); }
float scratch(float2 p, float2 c, float R, float a0, float a1, float seed) {
  float2 d = p - c; float a = atan2(d.y, d.x); if (a < a0 || a > a1) return 0;
  float u = (a - a0) / (a1 - a0), wob = 0.006 * sin(a * 37 + seed) + 0.003 * sin(a * 91 + seed * 2.1);
  float dist = abs(length(d) - R - wob), wd = 0.0010 + 0.0018 * sin(u * 3.14159);
  return sin(u * 3.14159) * smoothstep(0.25, 0.65, vnoise(float2(u * 22, seed))) * (1 - smoothstep(wd * 0.5, wd * 1.6, dist)); }
float number(float2 q, float x0, int v) {
  float gx = (q.x - x0) / 0.0106; if (gx < 0 || gx >= 3 || q.y < -0.0075 || q.y > 0.0075) return 0;
  int cell = (int)gx; float fx = (gx - cell) * 1.3; if (fx >= 1) return 0;
  int dg = cell == 0 ? (v / 100) % 10 : (cell == 1 ? (v / 10) % 10 : v % 10);
  if (cell == 0 && v < 100) return 0;
  if (cell == 1 && v < 10) return 0;
  return seg(float2(fx, (q.y + 0.0075) / 0.015), dg);
}
Texture2D tex : register(t0);
SamplerState smp : register(s0);
struct V { float4 p : SV_Position; float2 uv : UV; };
V vs(uint id : SV_VertexID) {
  V o; o.uv = float2((id << 1) & 2, id & 2);
  o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
float3 rot(float4 q, float3 v) { float3 t = 2 * cross(q.xyz, v); return v + q.w * t + cross(q.xyz, t); }
float3 lin(float3 c) { return pow(saturate(c), 2.2); }
float3 ET(int2 p) { float w, h; tex.GetDimensions(w, h); return tex.Load(int3(clamp(p, int2(0, 0), int2(w - 1, h - 1)), 0)).rgb; }
float EL(float3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }
void ESet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {
  float dc = lD - lC, cb = lC - lB; float lenX = 1.0 / max(max(abs(dc), abs(cb)), 1e-6); float dirX = lD - lB; dir.x += dirX * w; lenX = saturate(abs(dirX) * lenX); lenX *= lenX; len += lenX * w;
  float ec = lE - lC, ca = lC - lA; float lenY = 1.0 / max(max(abs(ec), abs(ca)), 1e-6); float dirY = lE - lA; dir.y += dirY * w; lenY = saturate(abs(dirY) * lenY); lenY *= lenY; len += lenY * w;
}
void ETap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {
  float2 v = float2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len;
  float d2 = min(v.x * v.x + v.y * v.y, clp);
  float wB = 2.0 / 5.0 * d2 - 1.0, wA = lob * d2 - 1.0; wB *= wB; wA *= wA; wB = 25.0 / 16.0 * wB - (25.0 / 16.0 - 1.0);
  float w = wB * wA; aC += c * w; aW += w;
}
float3 easu(float2 s) {
  float tw, th; tex.GetDimensions(tw, th);
  float2 pp = s * float2(tw, th) - 0.5; float2 fp = floor(pp); pp -= fp; int2 f0 = int2(fp);
  float3 b = ET(f0 + int2(0, -1)), c = ET(f0 + int2(1, -1)), e = ET(f0 + int2(-1, 0)), f = ET(f0), g = ET(f0 + int2(1, 0)), h = ET(f0 + int2(2, 0));
  float3 i = ET(f0 + int2(-1, 1)), j = ET(f0 + int2(0, 1)), k = ET(f0 + int2(1, 1)), l = ET(f0 + int2(2, 1)), n = ET(f0 + int2(0, 2)), o = ET(f0 + int2(1, 2));
  float bL = EL(b), cL = EL(c), eL = EL(e), fL = EL(f), gL = EL(g), hL = EL(h), iL = EL(i), jL = EL(j), kL = EL(k), lL = EL(l), nL = EL(n), oL = EL(o);
  float2 dir = 0; float len = 0;
  ESet(dir, len, (1 - pp.x) * (1 - pp.y), bL, eL, fL, gL, jL);
  ESet(dir, len, pp.x * (1 - pp.y), cL, fL, gL, hL, kL);
  ESet(dir, len, (1 - pp.x) * pp.y, fL, iL, jL, kL, nL);
  ESet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
  float2 dir2 = dir * dir; float dirR = dir2.x + dir2.y; bool zro = dirR < 1.0 / 32768.0;
  dirR = zro ? 1.0 : rsqrt(dirR); dir.x = zro ? 1.0 : dir.x; dir *= dirR;
  len = len * 0.5; len *= len;
  float stretch = (dir.x * dir.x + dir.y * dir.y) / max(max(abs(dir.x), abs(dir.y)), 1e-6);
  float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
  float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len; float clp = 1.0 / lob;
  float3 mn = min(min(f, g), min(j, k)), mx = max(max(f, g), max(j, k));
  float3 aC = 0; float aW = 0;
  ETap(aC, aW, float2(0, -1) - pp, dir, len2, lob, clp, b); ETap(aC, aW, float2(1, -1) - pp, dir, len2, lob, clp, c);
  ETap(aC, aW, float2(-1, 1) - pp, dir, len2, lob, clp, i); ETap(aC, aW, float2(0, 1) - pp, dir, len2, lob, clp, j);
  ETap(aC, aW, float2(0, 0) - pp, dir, len2, lob, clp, f); ETap(aC, aW, float2(-1, 0) - pp, dir, len2, lob, clp, e);
  ETap(aC, aW, float2(1, 1) - pp, dir, len2, lob, clp, k); ETap(aC, aW, float2(2, 1) - pp, dir, len2, lob, clp, l);
  ETap(aC, aW, float2(2, 0) - pp, dir, len2, lob, clp, h); ETap(aC, aW, float2(1, 0) - pp, dir, len2, lob, clp, g);
  ETap(aC, aW, float2(1, 2) - pp, dir, len2, lob, clp, o); ETap(aC, aW, float2(0, 2) - pp, dir, len2, lob, clp, n);
  return min(mx, max(mn, aC / aW));
}
float3 screenPix(float2 s) {
  float2 gx = ddx(s), gy = ddy(s); float3 r = tex.SampleGrad(smp, s, gx, gy).rgb; float2 d = max(abs(gx), abs(gy));
  [branch] if (xh2.w > 0) {
    float3 c = easu(s);
    float3 n = tex.SampleLevel(smp, s + float2(d.x, 0), 0).rgb + tex.SampleLevel(smp, s - float2(d.x, 0), 0).rgb + tex.SampleLevel(smp, s + float2(0, d.y), 0).rgb + tex.SampleLevel(smp, s - float2(0, d.y), 0).rgb;
    r = c + (c - n * 0.25) * xh2.w;
  } else if (xh2.w < 0) {
    float3 n = tex.SampleGrad(smp, s + float2(d.x, 0), gx, gy).rgb + tex.SampleGrad(smp, s - float2(d.x, 0), gx, gy).rgb + tex.SampleGrad(smp, s + float2(0, d.y), gx, gy).rgb + tex.SampleGrad(smp, s - float2(0, d.y), gx, gy).rgb;
    r = r + (r - n * 0.25) * -xh2.w;
  }
  return r;
}
float3 sharp(float2 uv, bool outer) {
  float3 c = (xh2.w > 0.5 && abs(misc.x - 1) < 0.1 && !outer) ? easu(uv) : tex.Sample(smp, uv).rgb; if (xh2.z <= 0) return c;
  float w, h; tex.GetDimensions(w, h); float2 d = float2(1 / w, 1 / h);
  float3 a = tex.Sample(smp, uv + float2(-d.x, -d.y)).rgb, b = tex.Sample(smp, uv + float2(0, -d.y)).rgb, cc = tex.Sample(smp, uv + float2(d.x, -d.y)).rgb;
  float3 dl = tex.Sample(smp, uv + float2(-d.x, 0)).rgb, f = tex.Sample(smp, uv + float2(d.x, 0)).rgb;
  float3 g = tex.Sample(smp, uv + float2(-d.x, d.y)).rgb, hh = tex.Sample(smp, uv + float2(0, d.y)).rgb, ii = tex.Sample(smp, uv + float2(d.x, d.y)).rgb;
  float3 mnC = min(min(min(dl, c), min(f, b)), hh), mxC = max(max(max(dl, c), max(f, b)), hh);
  float3 mn = mnC + min(mnC, min(min(a, cc), min(g, ii))), mx = mxC + max(mxC, max(max(a, cc), max(g, ii)));
  float3 amp = sqrt(saturate(min(mn, 2.0 - mx) / max(mx, 1e-5)));
  float3 wt = amp * (-1.0 / lerp(8.0, 5.0, saturate(xh2.z * 0.8)));
  return saturate(((b + dl + f + hh) * wt + c) / (1.0 + 4.0 * wt));
}
float4 ps(V i) : SV_Target {
  float2 t = float2(lerp(eyeTan.x, eyeTan.y, i.uv.x), lerp(eyeTan.z, eyeTan.w, i.uv.y));
  float m = misc.x;
  if (m < 0.5) {
    float3 eyeCol = misc.y < 0.5 ? float3(1, 0.1, 0.1) : float3(0.15, 0.3, 1);
    float r = degrees(atan(length(t)));
    float w = fwidth(r) * 1.5;
    float ring = 1 - smoothstep(w, w * 1.5, abs(frac(r / 10 + 0.5) - 0.5) * 10);
    float major = (abs(frac(r / 40 + 0.5) - 0.5) * 40 < w * 1.5) ? 1 : 0;
    float axis = (abs(t.x) < 0.004 || abs(t.y) < 0.004) ? 1 : 0;
    float3 c = eyeCol * 0.08 + eyeCol * ring * 0.7 + eyeCol * axis * 0.5 + eyeCol * major;
    if (abs(t.x) < 0.012 && abs(t.y) < 0.09 || abs(t.y) < 0.012 && abs(t.x) < 0.09) c = eyeCol;
    float2 e = min(i.uv, 1 - i.uv);
    if (min(e.x, e.y) < 0.006) c = float3(1, 1, 1);
    return float4(c, 1);
  }
  if (m < 1.5) {
    float2 tz = t, lc = float2(0, 0), tc = float2(0, 0); float lr = 0, sk = 0, zq = 1; bool scope = false;
    if (xh3.x > 0.001 && misc.z > 0.5 && xhair.w > 0.5) {
      float3 dpz = normalize(ptrO.xyz + ptrD.xyz * xhair.x - eyeP.xyz); float3 vl = rot(float4(-eyeQ.xyz, eyeQ.w), dpz);
      if (vl.z < -0.1) { tc = vl.xy / -vl.z; sk = xh3.x * xh3.x * (3 - 2 * xh3.x); scope = true;
        lc = float2(0, -1.8 * (1 - sk)); lr = 0.60;
        zq = 1 + (xh3.z - 1) * sk; if (length(t - lc) < lr) tz = tc + (t - lc) / zq; } }
    float2 uv = float2((tz.x - srcTan.x) / (srcTan.y - srcTan.x), (srcTan.z - tz.y) / (srcTan.z - srcTan.w));
    float3 sc0 = (misc.w < 0.5 || any(uv < 0) || any(uv > 1)) ? float3(0, 0, 0) : lin(sharp(uv, xh4.w > 0 && dot(t, t) > xh4.w * xh4.w));
    float rS = length(t - lc), wS = max(fwidth(rS), 1e-5) * 1.2;
    if (scope) {
      float r = rS, w = wS, rim = lr * 1.22, body = lr * 2.8; float2 dq = (t - lc) / max(r, 1e-5); float lit = saturate(dq.y * 0.5 + 0.5);
      float3 lens = sc0;
      if (r < lr) {
        float ca = 0.010 * (r / lr) * (r / lr); float2 dv = (t - lc) / zq * ca;
        float2 tR = tz + dv, tB = tz - dv;
        float2 uR = float2((tR.x - srcTan.x) / (srcTan.y - srcTan.x), (srcTan.z - tR.y) / (srcTan.z - srcTan.w)), uB = float2((tB.x - srcTan.x) / (srcTan.y - srcTan.x), (srcTan.z - tB.y) / (srcTan.z - srcTan.w));
        if (misc.w > 0.5 && all(uR >= 0) && all(uR <= 1)) lens.r = lin(tex.SampleLevel(smp, uR, 0).rgb).r;
        if (misc.w > 0.5 && all(uB >= 0) && all(uB <= 1)) lens.b = lin(tex.SampleLevel(smp, uB, 0).rgb).b;
      }
      lens *= (1 - 0.75 * smoothstep(lr * 0.62, lr, r)) * float3(0.95, 1.0, 1.05);
      float2 pq = (t - lc) / lr;
      lens += 0.030 * saturate(1 - length(pq - float2(-0.45, 0.45)) * 2.5);
      { float ang = atan2(pq.y, pq.x); lens += 0.07 * smoothstep(0.80, 0.93, r / lr) * (1 - smoothstep(0.93, 0.99, r / lr)) * saturate(cos(ang - 2.2) * 1.6 - 0.6); }
      { float s = 0.018 * scratch(pq, float2(-1.8, -1.2), 2.3, 0.45, 0.80, 3.1) + 0.012 * scratch(pq, float2(2.0, 1.6), 2.2, -2.62, -2.35, 7.7) + 0.015 * scratch(pq, float2(0.3, -2.6), 2.2, 1.50, 1.95, 12.9)
          + 0.007 * scratch(pq, float2(-0.4, 2.9), 2.6, -1.75, -1.45, 21.3);
        lens += s; }
      { float2 g = pq * 7; float2 cl = floor(g); float h = hash21(cl + 5.3);
        if (h > 0.94) { float2 cc = cl + 0.3 + 0.4 * float2(hash21(cl + 1.7), hash21(cl + 9.1)); float dd = length(g - cc); lens += 0.012 * (1 - smoothstep(0.02, 0.06 + 0.06 * hash21(cl + 3.3), dd)); } }
      lens += 0.06 * (1 - smoothstep(0, w * 2, abs(r - lr * 0.99)));
      const float3 gun = float3(0.040, 0.044, 0.050);
      float rr = r / lr;
      float grain = fbm(float2(rr * 140.0 + dq.x * 2.0, dq.y * 2.0)),   wear = fbm(pq * 9.0 + 3.7), chip = smoothstep(0.66, 0.72, wear) * smoothstep(0.4, 0.6, fbm(pq * 31.0));
      float3 eyepiece = gun * (0.55 + 1.5 * lit) * (0.75 + 0.5 * grain) * (0.85 + 0.3 * fbm(pq * 4.0));
      eyepiece = lerp(eyepiece, float3(0.10, 0.10, 0.105) * (0.6 + 0.9 * lit), chip * 0.8);
      eyepiece *= 1 - 0.65 * (1 - smoothstep(0, w * 2.5, abs(rr - 1.09) * lr)) - 0.5 * (1 - smoothstep(0, w * 2.5, abs(rr - 1.17) * lr));
      eyepiece += 0.012 * lit * (1 - smoothstep(0, w * 2, abs(rr - 1.025) * lr));
      eyepiece *= 1 - 0.6 * smoothstep(1.17, 1.22, rr);
      float3 tube = float3(0, 0, 0);
      float3 outside = sc0 * (1 - sk);
      float3 o = lerp(outside, tube, 1 - smoothstep(body - lr * 0.25, body + lr * 0.25, r));
      o = lerp(o, eyepiece, 1 - smoothstep(rim - w, rim + w, r));
      o = lerp(o, lens, 1 - smoothstep(lr - w, lr + w, r));
      sc0 = lerp(sc0, o, saturate(xh3.x * 4));
    }
    if (misc.z > 0.5 && !(scope && sk > 0.3 && rS > lr)) {
      float2 tq = scope ? t + (tc - lc) * sk : t;
      float3 d0 = normalize(rot(eyeQ, float3(tq.x, tq.y, -1)));
      if (xhair.w > 0.5) {
        float3 dp = normalize(ptrO.xyz + ptrD.xyz * xhair.x - eyeP.xyz);
        float cd = dot(d0, dp);
        if (cd > 0.9) {
          float3 ru = normalize(cross(dp, rot(eyeQ, float3(0, 1, 0))));
          float3 uu = cross(ru, dp);
          float2 q = (float2(dot(d0, ru), dot(d0, uu)) / cd + float2(0, xh2.x)) / (xh2.y * 1.3 * (1 + 0.4 * xh3.x) * (1 + 0.30 * xh4.y));
          float2 ah = abs(q);
          float hexD = max(ah.x, dot(ah, float2(0.5, 0.866)));
          float ink = 0;
          { float ang = atan2(q.y, q.x); float c = abs(frac(ang / 1.0471976) - 0.5);
            if (abs(hexD - 0.0085) < 0.00085 && c > 0.17) ink = 1; }
          if (length(q) < 0.0012) ink = 1;
          { float2 A = float2(-0.0222, -0.0030), B = float2(-0.0120, -0.0205), Cc = float2(0.0120, -0.0205), D = float2(0.0222, -0.0030);
            float dB = seg2(q, B, Cc), dL = seg2(q, A, B), dR = seg2(q, Cc, D), dist = min(dB, min(dL, dR));
            float side = length(A - B), hl = 0.0120 + side, s;
            if (dist == dB) s = abs(q.x);
            else { float2 a0 = dist == dL ? B : Cc, a1 = dist == dL ? A : D; s = 0.0120 + saturate(dot(q - a0, a1 - a0) / dot(a1 - a0, a1 - a0)) * side; }
            float3 col = (xhair.y < 0.5 && xh3.y > 0.5) ? float3(1, 0.12, 0.08) : (xh3.w > 0.5 ? float3(1, 0.45, 0.05) : float3(0.05, 0.72, 0.78));
            float thick = 0.0021;
            bool belowTop = q.y <= A.y;
            if (belowTop && s <= hl * saturate(xh4.x)) { if (dist < thick + 0.0009) sc0 = lerp(sc0, float3(0, 0, 0), 0.4); if (dist < thick) sc0 = col; }
            float dOff = 0.0060; float2 uL = normalize(B - A), nL = float2(uL.y, -uL.x);
            float2 A2 = A + dOff * nL, B2 = A2 + uL * ((B.y - dOff - A2.y) / uL.y);
            A2 += uL * ((A.y - A2.y) / uL.y);
            float2 D2 = float2(-A2.x, A2.y), C2 = float2(-B2.x, B2.y);
            float d2 = min(seg2(q, B2, C2), min(seg2(q, A2, B2), seg2(q, C2, D2)));
            if (belowTop && d2 < 0.0006) sc0 = lerp(sc0, float3(0.03, 0.45, 0.5), 0.85); }          if (ink > 0.5) sc0 = float3(0.05, 0.85, 1);
          if (number(q * 1.25, 0.032 * 1.25, (int)xhair.y) > 0.5) sc0 = (xhair.y < 0.5 && xh3.y > 0.5) ? float3(1, 0.12, 0.08) : (xh3.w > 0.5 ? float3(1, 0.45, 0.05) : float3(0.05, 0.85, 1));
          if (xhair.z > 0.5 && number(q * 1.25, 0.061 * 1.25, (int)xhair.z) > 0.5) sc0 = float3(0.03, 0.55, 0.65);
        }
      }
    }
    return float4(sc0 * xh4.z, 1);
  }
  float3 d = normalize(rot(eyeQ, float3(t.x, t.y, -1)));
  float3 col = float3(0.004, 0.005, 0.008) + 0.01 * saturate(d.y * 0.5 + 0.5);
  float3 n = normalize(cross(scrX.xyz, scrY.xyz));
  float den = dot(d, n);
  float hitT = 1e6;
  if (abs(den) > 1e-4) {
    float k = dot(scrC.xyz - eyeP.xyz, n) / den;
    if (k > 0) {
      float3 h = eyeP.xyz + d * k - scrC.xyz;
      float2 uv = float2(dot(h, scrX.xyz) / dot(scrX.xyz, scrX.xyz), dot(h, scrY.xyz) / dot(scrY.xyz, scrY.xyz));
      if (all(abs(uv) <= 1)) {
        hitT = k;
        float2 s = uv * float2(0.5, -0.5) + 0.5;
        col = misc.w > 0.5 ? lin(screenPix(s)) : float3(0.02, 0.02, 0.03);
        if (cursor.z > 0.5) {
          float2 aspect = float2(length(scrX.xyz), length(scrY.xyz));
          if (length((s - cursor.xy) * aspect) < 0.012) col = float3(1, 1, 1);
        }
      }
    }
  }
  if (misc.z > 0.5) {
    float3 w0 = eyeP.xyz - ptrO.xyz;
    float a = dot(d, d), b = dot(d, ptrD.xyz), c2 = dot(ptrD.xyz, ptrD.xyz), dd = dot(d, w0), e2 = dot(ptrD.xyz, w0);
    float den2 = a * c2 - b * b;
    if (abs(den2) > 1e-6) {
      float sc = (b * e2 - c2 * dd) / den2, tc = (a * e2 - b * dd) / den2;
      if (sc > 0 && sc < hitT && tc > 0 && tc < 6) {
        float dist = length((w0 + d * sc) - ptrD.xyz * tc);
        if (dist < 0.0025 + sc * 0.0008) col = float3(0.2, 0.8, 1);
      }
    }
  }
  return float4(col * xh4.z, 1);
}
float4 pse(V i) : SV_Target { return float4(sharp(i.uv, false), 1); }
)HLSL";

struct CB {
  float eyeTan[4], srcTan[4], eyeQ[4], eyeP[4], scrC[4], scrX[4], scrY[4], ptrO[4], ptrD[4], misc[4], cursor[4], xhair[4], xh2[4], xh3[4], xh4[4];
};

static Shared* S; static HANDLE gFrameEvt;
static void* gBase;
static ID3D11Device* dev;
static ID3D11DeviceContext* ctx;
static ID3D11VertexShader* vsh;
static ID3D11PixelShader* psh; static ID3D11PixelShader* psE;
static ID3D11Buffer* cbuf;
static ID3D11SamplerState* smp;

struct EyeTex { ID3D11Texture2D* t = nullptr; ID3D11ShaderResourceView* srv = nullptr; uint32_t w = 0, h = 0, seq = 0; FrameMeta meta{}; ID3D11Texture2D* ct = nullptr; ID3D11ShaderResourceView* csrv = nullptr; ID3D11RenderTargetView* crtv = nullptr; uint32_t cw = 0, ch = 0, cseq = 0; ID3D11Texture2D* mt = nullptr; ID3D11ShaderResourceView* msrv = nullptr; uint32_t mw = 0, mh = 0; bool gpuTex = false; ID3D11Texture2D* sh[LP3VR_SLOTS] = {}; uint32_t shGen = 0; double arrived = 0; };
static EyeTex gEye[2]; static ID3D11Query* gCopyQ; static ID3D11Query* gCopyQe[2]; static bool gCopyPend[2];
static void GpuMark(int k); static void BuildEyeCache(int e); static double HNow();

static XrInstance inst;
static XrSystemId sys;
static XrSession sess;
static XrSpace spLocal, spView;
static XrSwapchain sc[2];
static std::vector<XrSwapchainImageD3D11KHR> scImg[2];
static std::vector<ID3D11RenderTargetView*> scRtv[2];
static uint32_t scW[2], scH[2];
static XrActionSet aset;
static XrAction aAim, aGrip, aTrig, aSqz, aStick, aStickClick, aA, aB, aX, aY, aMenu, aHaptic;
static XrPath hand[2];
static XrSpace spAim[2], spGrip[2];
static const float kScreenHalfH = 1.25f;
static float ScreenHalfW() { const EyeTex& t = gEye[0]; float a = (t.w && t.h) ? (float)t.w / (float)t.h : 1.f; return kScreenHalfH * a; }
static XrSessionState gState = XR_SESSION_STATE_UNKNOWN;
static bool gRunning, gGridOnly;

static XrQuaternionf QMul(XrQuaternionf a, XrQuaternionf b) {
  return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
           a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static XrQuaternionf QConj(XrQuaternionf q) { return { -q.x, -q.y, -q.z, q.w }; }
static XrVector3f QRot(XrQuaternionf q, XrVector3f v) {
  XrVector3f t{ 2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x) };
  return { v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z), v.z + q.w * t.z + (q.x * t.y - q.y * t.x) };
}
static XrPosef gRecenter{ {0, 0, 0, 1}, {0, 0, 0} };
static XrPosef ToRel(const XrPosef& p) {
  XrQuaternionf inv = QConj(gRecenter.orientation);
  XrVector3f d{ p.position.x - gRecenter.position.x, p.position.y - gRecenter.position.y, p.position.z - gRecenter.position.z };
  return { QMul(inv, p.orientation), QRot(inv, d) };
}
static VrPose VP(const XrPosef& p) { return { p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w }; }
static XrPosef XP(const VrPose& p) { return { {p.qx, p.qy, p.qz, p.qw}, {p.px, p.py, p.pz} }; }
static void DoRecenter(const XrPosef& head) {
  XrVector3f f = QRot(head.orientation, { 0, 0, -1 });
  float yaw = atan2f(-f.x, -f.z);
  gRecenter.orientation = { 0, sinf(yaw / 2), 0, cosf(yaw / 2) };
  gRecenter.position = head.position;
  S->recenterCount++;
  Log("recentre #%u yaw=%.1f deg height=%.2f", S->recenterCount, yaw * 57.2958f, head.position.y);
}

static bool InitD3D(LUID luid, D3D_FEATURE_LEVEL minLevel) {
  IDXGIFactory1* f = nullptr; IDXGIAdapter1* ad = nullptr, *pick = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) return false;
  for (UINT i = 0; f->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; i++) {
    DXGI_ADAPTER_DESC1 d; ad->GetDesc1(&d);
    if (!memcmp(&d.AdapterLuid, &luid, sizeof luid)) { pick = ad; char n[128]; WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, n, 128, 0, 0); Log("adapter: %s", n); break; }
    ad->Release();
  }
  f->Release();
  D3D_FEATURE_LEVEL got;
  HRESULT hr = D3D11CreateDevice(pick, pick ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, 0, 0, &minLevel, 1, D3D11_SDK_VERSION, &dev, &got, &ctx);
  if (FAILED(hr)) { D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0; hr = D3D11CreateDevice(pick, pick ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, 0, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx); }
  if (FAILED(hr)) { Log("D3D11CreateDevice 0x%08x", (unsigned)hr); return false; }

  HMODULE dc = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!dc) { Log("d3dcompiler_47.dll missing"); return false; }
  auto comp = (pD3DCompile)GetProcAddress(dc, "D3DCompile");
  ID3DBlob* bv = nullptr, *bp = nullptr, *err = nullptr;
  if (FAILED(comp(kShader, strlen(kShader), "lp3vr", 0, 0, "vs", "vs_5_0", 0, 0, &bv, &err))) { Log("vs: %s", err ? (char*)err->GetBufferPointer() : "?"); return false; }
  if (FAILED(comp(kShader, strlen(kShader), "lp3vr", 0, 0, "ps", "ps_5_0", 0, 0, &bp, &err))) { Log("ps: %s", err ? (char*)err->GetBufferPointer() : "?"); return false; }
  dev->CreateVertexShader(bv->GetBufferPointer(), bv->GetBufferSize(), 0, &vsh);
  dev->CreatePixelShader(bp->GetBufferPointer(), bp->GetBufferSize(), 0, &psh);
  { ID3DBlob* be = nullptr; if (SUCCEEDED(comp(kShader, strlen(kShader), "lp3vr", 0, 0, "pse", "ps_5_0", 0, 0, &be, &err))) { dev->CreatePixelShader(be->GetBufferPointer(), be->GetBufferSize(), 0, &psE); be->Release(); } else Log("pse: %s", err ? (char*)err->GetBufferPointer() : "?"); }
  D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(CB); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  dev->CreateBuffer(&bd, 0, &cbuf);
  D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
  dev->CreateSamplerState(&sd, &smp);
  return true;
}

static uint32_t gDrawMode = MODE_SCREEN, gLastFlatSeq; static bool gHoldEye0;
static void UpdateDrawMode() {
  uint32_t want = S->mode, l0 = S->latest[0], l1 = S->latest[1];
  bool have0 = l0 < LP3VR_SLOTS, have1 = l1 < LP3VR_SLOTS;
  FrameMeta m0{}, m1{}; if (have0) m0 = S->meta[0][l0]; if (have1) m1 = S->meta[1][l1];
  static uint32_t flatRun; if (have0 && m0.flat) { if (m0.seq > gLastFlatSeq) flatRun++; } else flatRun = 0;
  if (have0 && m0.flat && m0.seq > gLastFlatSeq) gLastFlatSeq = m0.seq;
  gHoldEye0 = false;
  if (flatRun >= 3 && want == MODE_STEREO) { gDrawMode = MODE_SCREEN; return; }
  if (want == MODE_SCREEN) { if (gDrawMode != MODE_SCREEN && have0 && m0.flat) gDrawMode = MODE_SCREEN; else if (gDrawMode != MODE_SCREEN && gDrawMode != MODE_STEREO) gDrawMode = MODE_SCREEN; }
  else if (want == MODE_STEREO) {
    bool ready = have0 && have1 && !m0.flat && !m1.flat && m0.seq > gLastFlatSeq && m1.seq > gLastFlatSeq;
    if (ready) gDrawMode = MODE_STEREO; else if (gDrawMode != MODE_STEREO) gHoldEye0 = have0 && !m0.flat;
  } else gDrawMode = want;
}
static void UploadEye(int e, uint32_t fixedSlot = 0xffffffffu, bool onlyPending = false) {
  if (!S) return;
  if (gCopyPend[e]) { if (gCopyQe[e] && ctx->GetData(gCopyQe[e], nullptr, 0, 0) == S_FALSE) return; gCopyPend[e] = false; S->reading[e] = 0xffffffff; }
  if (onlyPending) return;
  if ((int32_t)(S->snapHoldUntil - GetTickCount()) > 0 && gDrawMode == MODE_STEREO) return;
  uint32_t i = fixedSlot < LP3VR_SLOTS ? fixedSlot : S->latest[e];
  if (i >= LP3VR_SLOTS) return;
  S->reading[e] = i;
  MemoryBarrier();
  if (fixedSlot >= LP3VR_SLOTS && S->latest[e] != i) { i = S->latest[e]; if (i >= LP3VR_SLOTS) return; S->reading[e] = i; MemoryBarrier(); }
  FrameMeta m = S->meta[e][i];
  if (!m.w || !m.h || m.w > LP3VR_MAXW || m.h > LP3VR_MAXH || m.seq == gEye[e].seq) { S->reading[e] = 0xffffffff; return; }
  EyeTex& t = gEye[e];
  bool gpu = m.gpu != 0;
  if (gpu && t.shGen != m.gpu) {
    for (auto& x : t.sh) if (x) { x->Release(); x = nullptr; } t.shGen = 0;
    if (S->gpuGen != m.gpu) { S->reading[e] = 0xffffffff; return; }
    for (uint32_t s = 0; s < LP3VR_SLOTS; s++) { HRESULT hr = dev->OpenSharedResource((HANDLE)(uintptr_t)S->gpuHandle[e][s], __uuidof(ID3D11Texture2D), (void**)&t.sh[s]);
      if (FAILED(hr)) {
        for (auto& x : t.sh) if (x) { x->Release(); x = nullptr; } S->reading[e] = 0xffffffff;
        static uint32_t failGen[2], failN[2]; if (failGen[e] != m.gpu) { failGen[e] = m.gpu; failN[e] = 0; }
        bool moved = S->gpuGen != m.gpu; if (!moved) failN[e]++;
        static int lg; if (lg++ < 20) Log("eye %d: shared texture %u of round %u could not be opened 0x%08x (%s, try %u)", e, s, m.gpu, (unsigned)hr, moved ? "a newer round is already there" : "same round", failN[e]);
        if (failN[e] >= 30) { Log("eye %d: round %u keeps failing: back to memory", e, m.gpu); S->gpuFail = 1; }
        return; } }
    if (!gCopyQ) { D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 }; dev->CreateQuery(&qd, &gCopyQ); }
    t.shGen = m.gpu; Log("eye %d: images arrive on the graphics card (round %u)", e, m.gpu);
  }
  if (t.w != m.w || t.h != m.h || t.gpuTex != gpu) {
    if (t.srv) t.srv->Release();
    if (t.t) t.t->Release();
    t.srv = nullptr; t.t = nullptr;
    D3D11_TEXTURE2D_DESC d{}; d.Width = m.w; d.Height = m.h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    if (gpu) { d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE; } else { d.Usage = D3D11_USAGE_DYNAMIC; d.BindFlags = D3D11_BIND_SHADER_RESOURCE; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; }
    if (FAILED(dev->CreateTexture2D(&d, 0, &t.t))) { S->reading[e] = 0xffffffff; return; }
    dev->CreateShaderResourceView(t.t, 0, &t.srv);
    t.w = m.w; t.h = m.h; t.gpuTex = gpu;
    Log("eye %d image %ux%u%s", e, m.w, m.h, gpu ? " (graphics card)" : "");
  }
  D3D11_MAPPED_SUBRESOURCE ms; bool got = false;
  if (gpu) {
    if (t.sh[i]) { ctx->CopyResource(t.t, t.sh[i]); got = true; if (gCopyQ) { ctx->End(gCopyQ); for (int n = 0; ctx->GetData(gCopyQ, nullptr, 0, 0) == S_FALSE && n < 200000; n++) YieldProcessor(); } }
  } else if (SUCCEEDED(ctx->Map(t.t, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
    const uint8_t* src = FramePixels(gBase, e, i);
    for (uint32_t y = 0; y < m.h; y++) memcpy((uint8_t*)ms.pData + y * ms.RowPitch, src + y * m.w * 4, m.w * 4);
    ctx->Unmap(t.t, 0); got = true; }
  if (got) {
    t.meta = m; t.seq = m.seq; t.arrived = HNow();
    if (m.flat) {
      if (t.mw != m.w || t.mh != m.h) {
        if (t.msrv) t.msrv->Release(); if (t.mt) t.mt->Release(); t.msrv = nullptr; t.mt = nullptr; t.mw = t.mh = 0;
        D3D11_TEXTURE2D_DESC d{}; d.Width = m.w; d.Height = m.h; d.MipLevels = 0; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (SUCCEEDED(dev->CreateTexture2D(&d, 0, &t.mt)) && SUCCEEDED(dev->CreateShaderResourceView(t.mt, 0, &t.msrv))) { t.mw = m.w; t.mh = m.h; Log("screen image with smaller copies %ux%u", m.w, m.h); }
        else { if (t.mt) t.mt->Release(); t.mt = nullptr; t.msrv = nullptr; Log("screen image copies not available"); }
      }
      if (t.mt) { ctx->CopySubresourceRegion(t.mt, 0, 0, 0, 0, t.t, 0, nullptr); ctx->GenerateMips(t.msrv); }
    }
  }
  if (!gCopyPend[e]) S->reading[e] = 0xffffffff;
}

static bool CreateAction(XrAction* a, const char* name, XrActionType type, bool perHand) {
  XrActionCreateInfo ci{ XR_TYPE_ACTION_CREATE_INFO }; strcpy(ci.actionName, name); strcpy(ci.localizedActionName, name); ci.actionType = type;
  if (perHand) { ci.countSubactionPaths = 2; ci.subactionPaths = hand; }
  XRC(xrCreateAction(aset, &ci, a));
  return true;
}
static HANDLE gParent;
static uint32_t EyeLineCap() {
  wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); wchar_t* sl = wcsrchr(p, L'\\'); if (!sl) return 2400; wcscpy(sl + 1, L"lp3vr-resolution.txt");
  char b[16] = {}; if (FILE* f = _wfopen(p, L"r")) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
  if (!_strnicmp(b, "auto", 4)) return LP3VR_MAXH;
  int pct = atoi(b); uint32_t lines = pct >= 80 && pct <= 200 ? (uint32_t)(1440 * pct / 100) : 0; return lines > 2400 ? (lines > LP3VR_MAXH ? LP3VR_MAXH : lines) : 2400;
}
static bool PimaxRunning() {
  HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (sn == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{ sizeof pe }; bool found = false;
  for (BOOL ok = Process32FirstW(sn, &pe); ok && !found; ok = Process32NextW(sn, &pe)) { wchar_t n[MAX_PATH]; wcsncpy(n, pe.szExeFile, MAX_PATH - 1); n[MAX_PATH - 1] = 0; _wcslwr(n); if (wcsstr(n, L"pimax") || !wcsncmp(n, L"piservice", 9) || !wcsncmp(n, L"pi_server", 9)) found = true; }
  CloseHandle(sn); return found;
}
static const char* HeadsetFamily(const char* sys) {
  char s[XR_MAX_SYSTEM_NAME_SIZE] = {}; for (int i = 0; sys[i] && i < XR_MAX_SYSTEM_NAME_SIZE - 1; i++) s[i] = (char)tolower((unsigned char)sys[i]);
  if (strstr(s, "dream air se")) return "Pimax Dream Air SE";
  if (strstr(s, "dream air") || strstr(s, "dreamair")) return "Pimax Dream Air";
  if (strstr(s, "crystal super")) return "Pimax Crystal Super";
  if (strstr(s, "crystal light")) return "Pimax Crystal Light";
  if (strstr(s, "crystal")) return "Pimax Crystal";
  if (strstr(s, "pimax")) return "Pimax";
  if (strstr(s, "quest")) return "Meta Quest";
  if (strstr(s, "index")) return "Valve Index";
  if (strstr(s, "lighthouse") && PimaxRunning()) return "Pimax (SteamVR)";
  return "unknown";
}
static void WriteHeadsetInfo(const char* runtime, const char* sys, uint32_t recW, uint32_t recH, uint32_t eyeH) {
  wchar_t la[MAX_PATH], p[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH); if (!n || n >= MAX_PATH) return;
  swprintf(p, MAX_PATH, L"%s\\LP3VR\\headset.txt", la);
  unsigned oldH = 0; char oldSys[XR_MAX_SYSTEM_NAME_SIZE] = {};
  if (FILE* f = _wfopen(p, L"r")) { char ln[256]; while (fgets(ln, sizeof ln, f)) { sscanf(ln, "eyeHeight=%u", &oldH); if (!strncmp(ln, "system=", 7)) { strncpy(oldSys, ln + 7, sizeof oldSys - 1); oldSys[strcspn(oldSys, "\r\n")] = 0; } } fclose(f); }
  const char* fam = HeadsetFamily(sys);
  Log("headset profile: %s (system \"%s\", runtime \"%s\", recommended %ux%u per eye, eye image %u lines)", fam, sys, runtime, recW, recH, eyeH);
  if (oldH != eyeH || strcmp(oldSys, sys))
    Log("headset changed since the last start (was \"%s\", %u lines): the game picture fits it from the next start", oldSys[0] ? oldSys : "none", oldH);
  if (FILE* f = _wfopen(p, L"w")) { fprintf(f, "system=%s\nfamily=%s\nruntime=%s\nrecommendedWidth=%u\nrecommendedHeight=%u\neyeHeight=%u\n", sys, fam, runtime, recW, recH, eyeH); fclose(f); }
}
static bool gHasRefresh, gHasMask;
static PFN_xrEnumerateDisplayRefreshRatesFB pEnumRates; static PFN_xrGetDisplayRefreshRateFB pGetRate; static PFN_xrRequestDisplayRefreshRateFB pReqRate;
static void InitRefresh() {
  if (!gHasRefresh) return;
  xrGetInstanceProcAddr(inst, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction*)&pEnumRates);
  xrGetInstanceProcAddr(inst, "xrGetDisplayRefreshRateFB", (PFN_xrVoidFunction*)&pGetRate);
  xrGetInstanceProcAddr(inst, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction*)&pReqRate);
  if (!pEnumRates || !pReqRate) { gHasRefresh = false; return; }
  uint32_t n = 0; float r[16] = {};
  if (XR_FAILED(pEnumRates(sess, 16, &n, r))) n = 0;
  if (n > 8) n = 8;
  for (uint32_t i = 0; i < n; i++) S->refreshRates[i] = r[i];
  S->refreshCount = n;
  float now = 0; if (pGetRate) pGetRate(sess, &now); S->refreshNow = now;
  char list[128] = {}; for (uint32_t i = 0; i < n; i++) { char b[16]; sprintf(b, "%s%.0f", i ? " " : "", r[i]); strcat(list, b); }
  Log("refresh rates on offer: %s Hz, now %.1f Hz", n ? list : "none", now);
}
static void UpdateRefresh() {
  static uint32_t asked = 0;
  if (!gHasRefresh || !sess || !gRunning || !S->refreshCount) return;
  uint32_t want = S->refreshWant; if (want == asked) return;
  asked = want; if (!want) { Log("refresh rate: left to the headset software"); return; }
  float best = 0; for (uint32_t i = 0; i < S->refreshCount; i++) if (fabsf(S->refreshRates[i] - want) < fabsf(best - want)) best = S->refreshRates[i];
  XrResult r = pReqRate(sess, best); Log("refresh rate: %u Hz wanted, asked for %.1f Hz -> %d", want, best, (int)r);
}

static float gFsrRadius = 0.f;
static void LoadFsrRadius() {
  wchar_t la[MAX_PATH], p[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH); if (!n || n >= MAX_PATH) return;
  swprintf(p, MAX_PATH, L"%s\\LP3VR\\fsr-radius.txt", la);
  if (FILE* f = _wfopen(p, L"r")) { float v; if (fscanf(f, "%f", &v) == 1 && v >= 0.f && v <= 5.f) gFsrRadius = v; fclose(f); }
  Log("FSR radius: %.2f (0 = whole eye)", gFsrRadius);
}
static PFN_xrGetVisibilityMaskKHR pGetMask;
static std::vector<XrVector2f> gMaskV[2]; static std::vector<uint32_t> gMaskI[2];
static ID3D11Texture2D* gMaskDs[2]; static ID3D11DepthStencilView* gMaskDsv[2];
static ID3D11Buffer* gMaskVb[2]; static UINT gMaskVbCap[2];
static ID3D11VertexShader* gMaskVs; static ID3D11InputLayout* gMaskIl;
static ID3D11DepthStencilState* gMaskWrite; static ID3D11DepthStencilState* gMaskTest;
static bool gMaskOn;
static void LoadMask(int e) {
  gMaskV[e].clear(); gMaskI[e].clear(); if (!pGetMask) return;
  XrVisibilityMaskKHR m{ XR_TYPE_VISIBILITY_MASK_KHR };
  if (XR_FAILED(pGetMask(sess, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, e, XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR, &m)) || !m.vertexCountOutput || !m.indexCountOutput) { Log("visibility mask eye %d: none", e); return; }
  gMaskV[e].resize(m.vertexCountOutput); gMaskI[e].resize(m.indexCountOutput);
  m.vertexCapacityInput = m.vertexCountOutput; m.vertices = gMaskV[e].data(); m.indexCapacityInput = m.indexCountOutput; m.indices = gMaskI[e].data();
  if (XR_FAILED(pGetMask(sess, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, e, XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR, &m))) { gMaskV[e].clear(); gMaskI[e].clear(); return; }
  for (uint32_t i : gMaskI[e]) if (i >= gMaskV[e].size()) { gMaskV[e].clear(); gMaskI[e].clear(); Log("visibility mask eye %d: bad index, not used", e); return; }
  Log("visibility mask eye %d: %u triangles", e, (unsigned)(gMaskI[e].size() / 3));
}
static void InitMask() {
  wchar_t la[MAX_PATH], p[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
  if (n && n < MAX_PATH) { swprintf(p, MAX_PATH, L"%s\\LP3VR\\no-mask.txt", la); if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) { Log("visibility mask: switched off (no-mask.txt)"); return; } }
  if (!gHasMask) return;
  xrGetInstanceProcAddr(inst, "xrGetVisibilityMaskKHR", (PFN_xrVoidFunction*)&pGetMask); if (!pGetMask) return;
  static const char* kMaskShader = "float4 mvs(float2 p : POS) : SV_Position { return float4(p, 0, 1); }";
  HMODULE dc = LoadLibraryW(L"d3dcompiler_47.dll"); auto comp = dc ? (pD3DCompile)GetProcAddress(dc, "D3DCompile") : nullptr; if (!comp) return;
  ID3DBlob* b = nullptr, *err = nullptr;
  if (FAILED(comp(kMaskShader, strlen(kMaskShader), "lp3vr-mask", 0, 0, "mvs", "vs_5_0", 0, 0, &b, &err))) { Log("mask vs: %s", err ? (char*)err->GetBufferPointer() : "?"); return; }
  D3D11_INPUT_ELEMENT_DESC el{ "POS", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
  bool ok = SUCCEEDED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), 0, &gMaskVs)) && SUCCEEDED(dev->CreateInputLayout(&el, 1, b->GetBufferPointer(), b->GetBufferSize(), &gMaskIl));
  b->Release(); if (!ok) return;
  D3D11_DEPTH_STENCIL_DESC dd{}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
  if (FAILED(dev->CreateDepthStencilState(&dd, &gMaskWrite))) return;
  dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_LESS;
  if (FAILED(dev->CreateDepthStencilState(&dd, &gMaskTest))) return;
  for (int e = 0; e < 2; e++) {
    D3D11_TEXTURE2D_DESC td{}; td.Width = scW[e]; td.Height = scH[e]; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_D16_UNORM; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(dev->CreateTexture2D(&td, 0, &gMaskDs[e])) || FAILED(dev->CreateDepthStencilView(gMaskDs[e], 0, &gMaskDsv[e]))) return;
    LoadMask(e);
  }
  gMaskOn = true;
}
static bool PrepareMask(int e, const XrFovf& lf) {
  if (!gMaskOn || gMaskI[e].empty()) return false;
  float l = tanf(lf.angleLeft), r = tanf(lf.angleRight), u = tanf(lf.angleUp), d = tanf(lf.angleDown);
  if (r - l < 1e-4f || u - d < 1e-4f) return false;
  UINT n = (UINT)gMaskI[e].size();
  if (!gMaskVb[e] || gMaskVbCap[e] < n) {
    if (gMaskVb[e]) { gMaskVb[e]->Release(); gMaskVb[e] = nullptr; }
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = n * 8; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&bd, 0, &gMaskVb[e]))) { gMaskVb[e] = nullptr; return false; } gMaskVbCap[e] = n; }
  D3D11_MAPPED_SUBRESOURCE ms; if (FAILED(ctx->Map(gMaskVb[e], 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
  float* o = (float*)ms.pData;
  for (uint32_t i : gMaskI[e]) { XrVector2f v = gMaskV[e][i]; float x = v.x * 1.06f, y = v.y * 1.06f;
    *o++ = (2.f * x - (l + r)) / (r - l); *o++ = (2.f * y - (u + d)) / (u - d); }
  ctx->Unmap(gMaskVb[e], 0);
  ctx->ClearDepthStencilView(gMaskDsv[e], D3D11_CLEAR_DEPTH, 1.f, 0);
  D3D11_VIEWPORT vp{ 0, 0, (float)scW[e], (float)scH[e], 0, 1 }; ctx->RSSetViewports(1, &vp);
  ctx->OMSetRenderTargets(0, nullptr, gMaskDsv[e]); ctx->OMSetDepthStencilState(gMaskWrite, 0);
  UINT stride = 8, off = 0; ctx->IASetVertexBuffers(0, 1, &gMaskVb[e], &stride, &off); ctx->IASetInputLayout(gMaskIl);
  ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->VSSetShader(gMaskVs, 0, 0); ctx->PSSetShader(nullptr, 0, 0);
  ctx->Draw(n, 0);
  ID3D11Buffer* nb = nullptr; ctx->IASetVertexBuffers(0, 1, &nb, &stride, &off); ctx->IASetInputLayout(nullptr);
  ctx->OMSetDepthStencilState(gMaskTest, 0);
  return true;
}

static int ProbeHeadset() {
  XrInstance pinst = XR_NULL_HANDLE;
  XrInstanceCreateInfo ii{ XR_TYPE_INSTANCE_CREATE_INFO };
  strcpy(ii.applicationInfo.applicationName, "LP3VR probe"); ii.applicationInfo.applicationVersion = 1;
  strcpy(ii.applicationInfo.engineName, "LP3VR"); ii.applicationInfo.engineVersion = 1;
  ii.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  if (XR_FAILED(xrCreateInstance(&ii, &pinst))) { Log("probe: no OpenXR runtime"); return 2; }
  XrInstanceProperties ip{ XR_TYPE_INSTANCE_PROPERTIES }; xrGetInstanceProperties(pinst, &ip);
  XrSystemGetInfo sg{ XR_TYPE_SYSTEM_GET_INFO }; sg.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY; XrSystemId psys = XR_NULL_SYSTEM_ID;
  XrResult r = xrGetSystem(pinst, &sg, &psys);
  if (XR_FAILED(r)) { Log("probe: no headset yet (%d), runtime %s", (int)r, ip.runtimeName); xrDestroyInstance(pinst); return 3; }
  XrSystemProperties sp{ XR_TYPE_SYSTEM_PROPERTIES }; xrGetSystemProperties(pinst, psys, &sp);
  uint32_t n = 0; std::vector<XrViewConfigurationView> vv;
  if (XR_SUCCEEDED(xrEnumerateViewConfigurationViews(pinst, psys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &n, nullptr)) && n >= 2) {
    vv.assign(n, { XR_TYPE_VIEW_CONFIGURATION_VIEW }); xrEnumerateViewConfigurationViews(pinst, psys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, n, &n, vv.data()); }
  if (vv.size() < 2) { Log("probe: no view sizes"); xrDestroyInstance(pinst); return 4; }
  uint32_t h = vv[0].recommendedImageRectHeight, cap = EyeLineCap(); if (h > cap) h = cap; if (h > vv[0].maxImageRectHeight) h = vv[0].maxImageRectHeight;
  WriteHeadsetInfo(ip.runtimeName, sp.systemName, vv[0].recommendedImageRectWidth, vv[0].recommendedImageRectHeight, h);
  xrDestroyInstance(pinst);
  return 0;
}

static bool InitXr() {
  const char* ext[3] = { XR_KHR_D3D11_ENABLE_EXTENSION_NAME }; uint32_t extN = 1;
  { uint32_t n = 0; std::vector<XrExtensionProperties> ep;
    if (XR_SUCCEEDED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr)) && n) { ep.assign(n, { XR_TYPE_EXTENSION_PROPERTIES }); xrEnumerateInstanceExtensionProperties(nullptr, n, &n, ep.data()); }
    for (auto& e : ep) {
      if (!strcmp(e.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) { ext[extN++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME; gHasRefresh = true; }
      else if (!strcmp(e.extensionName, XR_KHR_VISIBILITY_MASK_EXTENSION_NAME)) { ext[extN++] = XR_KHR_VISIBILITY_MASK_EXTENSION_NAME; gHasMask = true; } }
    Log("extensions: refresh rate %d, visibility mask %d", (int)gHasRefresh, (int)gHasMask); }
  XrInstanceCreateInfo ii{ XR_TYPE_INSTANCE_CREATE_INFO };
  strcpy(ii.applicationInfo.applicationName, "LP3VR"); ii.applicationInfo.applicationVersion = 1;
  strcpy(ii.applicationInfo.engineName, "LP3VR"); ii.applicationInfo.engineVersion = 1;
  ii.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  ii.enabledExtensionCount = extN; ii.enabledExtensionNames = ext;
  XRC(xrCreateInstance(&ii, &inst));
  XrInstanceProperties ip{ XR_TYPE_INSTANCE_PROPERTIES }; xrGetInstanceProperties(inst, &ip);
  Log("runtime: %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion), XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
  XrSystemGetInfo sg{ XR_TYPE_SYSTEM_GET_INFO }; sg.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  { XrResult r = xrGetSystem(inst, &sg, &sys); DWORD t0 = GetTickCount(); bool told = false;
    while (r == XR_ERROR_FORM_FACTOR_UNAVAILABLE && GetTickCount() - t0 < 120000 && !(gParent && WaitForSingleObject(gParent, 0) == WAIT_OBJECT_0)) {
      if (!told) { told = true; Log("headset not available yet: waiting for it (up to 2 minutes)"); }
      Sleep(1000); r = xrGetSystem(inst, &sg, &sys); }
    if (told && r == XR_SUCCESS) Log("headset available after %lu ms", GetTickCount() - t0);
    if (XR_FAILED(r)) { Log("FAIL xrGetSystem -> %d", (int)r); return false; } }
  XrSystemProperties sp{ XR_TYPE_SYSTEM_PROPERTIES }; xrGetSystemProperties(inst, sys, &sp);
  Log("system: %s", sp.systemName);
  PFN_xrGetD3D11GraphicsRequirementsKHR getReq = nullptr;
  XRC(xrGetInstanceProcAddr(inst, "xrGetD3D11GraphicsRequirementsKHR", (PFN_xrVoidFunction*)&getReq));
  XrGraphicsRequirementsD3D11KHR req{ XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR };
  XRC(getReq(inst, sys, &req));
  if (!InitD3D(req.adapterLuid, req.minFeatureLevel)) return false;

  XrGraphicsBindingD3D11KHR gb{ XR_TYPE_GRAPHICS_BINDING_D3D11_KHR }; gb.device = dev;
  XrSessionCreateInfo sci{ XR_TYPE_SESSION_CREATE_INFO }; sci.next = &gb; sci.systemId = sys;
  XRC(xrCreateSession(inst, &sci, &sess));
  XrReferenceSpaceCreateInfo rs{ XR_TYPE_REFERENCE_SPACE_CREATE_INFO }; rs.poseInReferenceSpace.orientation.w = 1;
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; XRC(xrCreateReferenceSpace(sess, &rs, &spLocal));
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW; XRC(xrCreateReferenceSpace(sess, &rs, &spView));

  uint32_t n = 0; XRC(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &n, nullptr));
  std::vector<XrViewConfigurationView> vv(n, { XR_TYPE_VIEW_CONFIGURATION_VIEW });
  XRC(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, n, &n, vv.data()));
  uint32_t fc = 0; XRC(xrEnumerateSwapchainFormats(sess, 0, &fc, nullptr));
  std::vector<int64_t> fm(fc); XRC(xrEnumerateSwapchainFormats(sess, fc, &fc, fm.data()));
  int64_t want[] = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB };
  int64_t fmt = 0; for (auto w : want) { for (auto f : fm) if (f == w) { fmt = f; break; } if (fmt) break; }
  if (!fmt) { Log("no sRGB swapchain format"); return false; }
  for (int e = 0; e < 2; e++) {
    XrSwapchainCreateInfo ci{ XR_TYPE_SWAPCHAIN_CREATE_INFO };
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = fmt; ci.sampleCount = 1; ci.width = (uint32_t)(vv[e].recommendedImageRectWidth * 1.45f); ci.height = vv[e].recommendedImageRectHeight;
    { uint32_t cap = EyeLineCap(); if (ci.height > cap) { ci.width = (uint32_t)((uint64_t)ci.width * cap / ci.height); ci.height = cap; } }
    if (ci.width > vv[e].maxImageRectWidth) ci.width = vv[e].maxImageRectWidth; if (ci.height > vv[e].maxImageRectHeight) ci.height = vv[e].maxImageRectHeight;
    ci.faceCount = 1; ci.arraySize = 1; ci.mipCount = 1;
    XRC(xrCreateSwapchain(sess, &ci, &sc[e]));
    scW[e] = ci.width; scH[e] = ci.height;
    uint32_t c = 0; XRC(xrEnumerateSwapchainImages(sc[e], 0, &c, nullptr));
    scImg[e].assign(c, { XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR });
    XRC(xrEnumerateSwapchainImages(sc[e], c, &c, (XrSwapchainImageBaseHeader*)scImg[e].data()));
    scRtv[e].resize(c);
    for (uint32_t i = 0; i < c; i++) {
      D3D11_RENDER_TARGET_VIEW_DESC rd{}; rd.Format = (DXGI_FORMAT)fmt; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
      if (FAILED(dev->CreateRenderTargetView(scImg[e][i].texture, &rd, &scRtv[e][i]))) { Log("RTV failed"); return false; }
    }
    Log("swapchain eye %d: %ux%u fmt %lld", e, ci.width, ci.height, (long long)fmt);
  }
  WriteHeadsetInfo(ip.runtimeName, sp.systemName, vv[0].recommendedImageRectWidth, vv[0].recommendedImageRectHeight, scH[0]);
  InitRefresh(); InitMask(); LoadFsrRadius();

  xrStringToPath(inst, "/user/hand/left", &hand[0]); xrStringToPath(inst, "/user/hand/right", &hand[1]);
  XrActionSetCreateInfo as{ XR_TYPE_ACTION_SET_CREATE_INFO }; strcpy(as.actionSetName, "game"); strcpy(as.localizedActionSetName, "game");
  XRC(xrCreateActionSet(inst, &as, &aset));
  if (!CreateAction(&aAim, "aim", XR_ACTION_TYPE_POSE_INPUT, true) || !CreateAction(&aGrip, "grip", XR_ACTION_TYPE_POSE_INPUT, true) ||
      !CreateAction(&aTrig, "trigger", XR_ACTION_TYPE_FLOAT_INPUT, true) || !CreateAction(&aSqz, "squeeze", XR_ACTION_TYPE_FLOAT_INPUT, true) ||
      !CreateAction(&aStick, "stick", XR_ACTION_TYPE_VECTOR2F_INPUT, true) || !CreateAction(&aStickClick, "stickclick", XR_ACTION_TYPE_BOOLEAN_INPUT, true) ||
      !CreateAction(&aA, "a", XR_ACTION_TYPE_BOOLEAN_INPUT, false) || !CreateAction(&aB, "b", XR_ACTION_TYPE_BOOLEAN_INPUT, false) ||
      !CreateAction(&aX, "x", XR_ACTION_TYPE_BOOLEAN_INPUT, false) || !CreateAction(&aY, "y", XR_ACTION_TYPE_BOOLEAN_INPUT, false) ||
      !CreateAction(&aMenu, "menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false) || !CreateAction(&aHaptic, "haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, true)) return false;
  struct B { XrAction a; const char* p; } bs[] = {
    {aAim, "/user/hand/left/input/aim/pose"}, {aAim, "/user/hand/right/input/aim/pose"}, {aGrip, "/user/hand/left/input/grip/pose"}, {aGrip, "/user/hand/right/input/grip/pose"},
    {aTrig, "/user/hand/left/input/trigger/value"}, {aTrig, "/user/hand/right/input/trigger/value"}, {aSqz, "/user/hand/left/input/squeeze/value"}, {aSqz, "/user/hand/right/input/squeeze/value"},
    {aStick, "/user/hand/left/input/thumbstick"}, {aStick, "/user/hand/right/input/thumbstick"}, {aStickClick, "/user/hand/left/input/thumbstick/click"}, {aStickClick, "/user/hand/right/input/thumbstick/click"},
    {aA, "/user/hand/right/input/a/click"}, {aB, "/user/hand/right/input/b/click"}, {aX, "/user/hand/left/input/x/click"}, {aY, "/user/hand/left/input/y/click"}, {aMenu, "/user/hand/left/input/menu/click"},
    {aHaptic, "/user/hand/left/output/haptic"}, {aHaptic, "/user/hand/right/output/haptic"} };
  std::vector<XrActionSuggestedBinding> sb;
  for (auto& b : bs) { XrPath p; xrStringToPath(inst, b.p, &p); sb.push_back({ b.a, p }); }
  XrPath prof; xrStringToPath(inst, "/interaction_profiles/oculus/touch_controller", &prof);
  XrInteractionProfileSuggestedBinding ib{ XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING }; ib.interactionProfile = prof; ib.suggestedBindings = sb.data(); ib.countSuggestedBindings = (uint32_t)sb.size();
  XRC(xrSuggestInteractionProfileBindings(inst, &ib));
  {
    struct B2 { XrAction a; const char* p; } ix[] = {
      {aAim, "/user/hand/left/input/aim/pose"}, {aAim, "/user/hand/right/input/aim/pose"}, {aGrip, "/user/hand/left/input/grip/pose"}, {aGrip, "/user/hand/right/input/grip/pose"},
      {aTrig, "/user/hand/left/input/trigger/value"}, {aTrig, "/user/hand/right/input/trigger/value"}, {aSqz, "/user/hand/left/input/squeeze/value"}, {aSqz, "/user/hand/right/input/squeeze/value"},
      {aStick, "/user/hand/left/input/thumbstick"}, {aStick, "/user/hand/right/input/thumbstick"}, {aStickClick, "/user/hand/left/input/thumbstick/click"}, {aStickClick, "/user/hand/right/input/thumbstick/click"},
      {aA, "/user/hand/right/input/a/click"}, {aB, "/user/hand/right/input/b/click"}, {aX, "/user/hand/left/input/a/click"}, {aY, "/user/hand/left/input/b/click"}, {aMenu, "/user/hand/left/input/trackpad/force"},
      {aHaptic, "/user/hand/left/output/haptic"}, {aHaptic, "/user/hand/right/output/haptic"} };
    std::vector<XrActionSuggestedBinding> sb2; for (auto& b : ix) { XrPath p; xrStringToPath(inst, b.p, &p); sb2.push_back({ b.a, p }); }
    XrPath pi; xrStringToPath(inst, "/interaction_profiles/valve/index_controller", &pi);
    XrInteractionProfileSuggestedBinding ib2{ XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING }; ib2.interactionProfile = pi; ib2.suggestedBindings = sb2.data(); ib2.countSuggestedBindings = (uint32_t)sb2.size();
    XrResult r2 = xrSuggestInteractionProfileBindings(inst, &ib2); Log("index controller bindings: %d", (int)r2); }
  {
    struct B3 { XrAction a; const char* p; } sc3[] = {
      {aAim, "/user/hand/left/input/aim/pose"}, {aAim, "/user/hand/right/input/aim/pose"}, {aGrip, "/user/hand/left/input/grip/pose"}, {aGrip, "/user/hand/right/input/grip/pose"},
      {aTrig, "/user/hand/left/input/select/click"}, {aTrig, "/user/hand/right/input/select/click"}, {aMenu, "/user/hand/left/input/menu/click"},
      {aHaptic, "/user/hand/left/output/haptic"}, {aHaptic, "/user/hand/right/output/haptic"} };
    std::vector<XrActionSuggestedBinding> sb3; for (auto& b : sc3) { XrPath p; xrStringToPath(inst, b.p, &p); sb3.push_back({ b.a, p }); }
    XrPath ps; xrStringToPath(inst, "/interaction_profiles/khr/simple_controller", &ps);
    XrInteractionProfileSuggestedBinding ib3{ XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING }; ib3.interactionProfile = ps; ib3.suggestedBindings = sb3.data(); ib3.countSuggestedBindings = (uint32_t)sb3.size();
    XrResult r3 = xrSuggestInteractionProfileBindings(inst, &ib3); Log("simple controller bindings: %d", (int)r3); }
  XrSessionActionSetsAttachInfo at{ XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO }; at.countActionSets = 1; at.actionSets = &aset;
  XRC(xrAttachSessionActionSets(sess, &at));
  for (int h = 0; h < 2; h++) {
    XrActionSpaceCreateInfo ac{ XR_TYPE_ACTION_SPACE_CREATE_INFO }; ac.poseInActionSpace.orientation.w = 1; ac.subactionPath = hand[h];
    ac.action = aAim; XRC(xrCreateActionSpace(sess, &ac, &spAim[h]));
    ac.action = aGrip; XRC(xrCreateActionSpace(sess, &ac, &spGrip[h]));
  }
  return true;
}

static bool GetBool(XrAction a) { XrActionStateGetInfo g{ XR_TYPE_ACTION_STATE_GET_INFO }; g.action = a; XrActionStateBoolean s{ XR_TYPE_ACTION_STATE_BOOLEAN }; xrGetActionStateBoolean(sess, &g, &s); return s.isActive && s.currentState; }
static bool GetBoolH(XrAction a, int h) { XrActionStateGetInfo g{ XR_TYPE_ACTION_STATE_GET_INFO }; g.action = a; g.subactionPath = hand[h]; XrActionStateBoolean s{ XR_TYPE_ACTION_STATE_BOOLEAN }; xrGetActionStateBoolean(sess, &g, &s); return s.isActive && s.currentState; }
static float GetFloatH(XrAction a, int h) { XrActionStateGetInfo g{ XR_TYPE_ACTION_STATE_GET_INFO }; g.action = a; g.subactionPath = hand[h]; XrActionStateFloat s{ XR_TYPE_ACTION_STATE_FLOAT }; xrGetActionStateFloat(sess, &g, &s); return s.isActive ? s.currentState : 0; }

static double HNow() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; }
static double gHUpload, gHDraw, gHEnd; static uint32_t gHN; static double gHPeriod;
static bool gBothHeld; static DWORD gBothSince;
static uint32_t gLoggedPose[2];

static float gShiftPeak, gShiftLim; static uint32_t gShiftAll, gShiftOver, gMonoFrames, gMonoAll;
static float gYawAhead, gYawVel, gYawRaw, gYawLogPeak; static uint32_t gYawLastUs; static int gYawLast; static DWORD gYawLogT; static uint32_t gYawSamples;
static void UpdateYawAhead(double periodMs) {
  LARGE_INTEGER qf, qc; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qc);
  uint32_t nowUs = (uint32_t)(uint64_t)((double)qc.QuadPart * 1000000.0 / (double)qf.QuadPart);
  uint32_t us = S->gameYawUs; int yaw = S->gameYaw;
  if (us != gYawLastUs) {
    int32_t dt = (int32_t)(us - gYawLastUs);
    if (gYawLastUs && dt > 2000 && dt < 200000) {
      int dy = yaw - gYawLast; while (dy > 32768) dy -= 65536; while (dy < -32768) dy += 65536;
      float v = (float)dy / (float)dt;
      if (fabsf(v) > 0.11f) gYawVel = 0;
      else gYawVel += (v - gYawVel) * 0.5f;
      if (fabsf(v) <= 0.11f) gYawRaw += (v - gYawRaw) * 0.5f;
    } else gYawVel = 0;
    gYawLastUs = us; gYawLast = yaw; gYawSamples++;
  }
  if (fabsf(S->stick[1][0]) < 0.12f) gYawVel = 0;
  float ageUs = (float)(int32_t)(nowUs - us);
  if (ageUs > 100000.f) { gYawVel = 0; gYawRaw = 0; }
  float ahead = ageUs + (float)periodMs * 1000.f;
  if (ahead > 50000.f) ahead = 50000.f; if (ahead < 0) ahead = 0;
  gYawAhead = gYawVel * ahead * S->yawPred;
  float deg = fabsf(gYawVel) * 1000000.f * 360.f / 65536.f; if (deg > gYawLogPeak) gYawLogPeak = deg;
  if (GetTickCount() - gYawLogT > 5000) { gYawLogT = GetTickCount(); Log("turn: fastest %.0f deg/s, game yaw updates %u | shift wanted up to %.1f deg, limit %.1f deg, over the limit %u of %u | both eyes newest %u of %u frames", gYawLogPeak, gYawSamples, gShiftPeak, gShiftLim, gShiftOver, gShiftAll, gMonoFrames, gMonoAll); gMonoFrames = gMonoAll = 0; gYawLogPeak = 0; gYawSamples = 0; gShiftPeak = 0; gShiftAll = gShiftOver = 0; }
}
static int gShowEye[2] = { 0, 1 }; static bool gMonoTurn; static DWORD gMonoUntil;
static bool g2D, g2DRig;
static bool View2DPath(wchar_t* p) { wchar_t la[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH); if (!n || n >= MAX_PATH) return false; swprintf(p, MAX_PATH, L"%s\\LP3VR\\view-2d.txt", la); return true; }
static void View2DLoad() { wchar_t p[MAX_PATH]; if (!View2DPath(p)) return; if (FILE* f = _wfopen(p, L"r")) { int v = 0, w = 0; int n = fscanf(f, "%d %d", &v, &w); if (n >= 1) g2D = v == 1; if (n >= 2) g2DRig = w == 1; fclose(f); } Log("view: on foot %s, in the Rig %s", g2D ? "2D" : "3D", g2DRig ? "2D" : "3D"); }
static bool gSync = true, gTwoEyesFile;
static int SyncToggle(uint32_t btn) {
  { static bool told; if (!told) { told = true; Log("both eyes per step: always on (L3+A and L3+B switch nothing any more, always 3D)"); } gSync = true; (void)btn; return 0; }
  static bool loaded, was; if (!loaded) { loaded = true;
    { wchar_t ex[MAX_PATH]; GetModuleFileNameW(nullptr, ex, MAX_PATH); wchar_t* sl = wcsrchr(ex, L'\\'); if (sl) wcscpy(sl + 1, L"lp3vr-twoeyes.txt"); gTwoEyesFile = GetFileAttributesW(ex) != INVALID_FILE_ATTRIBUTES; }
    { wchar_t la[MAX_PATH], p[MAX_PATH]; if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) { swprintf(p, MAX_PATH, L"%s\\LP3VR\\sync-eyes.txt", la); if (FILE* f = _wfopen(p, L"r")) { int v = 0; if (fscanf(f, "%d", &v) == 1) gSync = v == 1; fclose(f); } } }
    if (gTwoEyesFile) gSync = true;
    Log("synchronous eyes (both eyes per step): %s", gSync ? "on (L3+A switches it off)" : "off (L3+A switches it on)"); }
  bool now = (btn & BTN_LSTICK) && (btn & BTN_A) && !(btn & BTN_RSTICK); int r = 0;
  if (now && !was) { gSync = !gSync; r = gSync ? 1 : 2; Log("synchronous eyes switched %s", gSync ? "on" : "off");
    wchar_t la[MAX_PATH], p[MAX_PATH]; if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) { swprintf(p, MAX_PATH, L"%s\\LP3VR\\sync-eyes.txt", la); if (FILE* f = _wfopen(p, L"w")) { fprintf(f, "%d\n", gSync ? 1 : 0); fclose(f); } } }
  was = now; return r;
}
static int View2DToggle(uint32_t btn) {
  g2D = g2DRig = false; (void)btn; return 0;
  static bool loaded, was; if (!loaded) { loaded = true; View2DLoad(); }
  bool now = (btn & BTN_LSTICK) && (btn & BTN_B) && !(btn & BTN_RSTICK); int r = 0;
  if (now && !was) { bool rig = S && S->inRig; bool& v = rig ? g2DRig : g2D; v = !v; r = v ? 1 : 2; Log("view switched to %s %s", v ? "2D" : "3D", rig ? "in the Rig" : "on foot");
    wchar_t p[MAX_PATH]; if (View2DPath(p)) if (FILE* f = _wfopen(p, L"w")) { fprintf(f, "%d %d\n", g2D ? 1 : 0, g2DRig ? 1 : 0); fclose(f); } }
  was = now; return r;
}
static void PickEyes(uint32_t mode) {
  float deg = fabsf(gYawVel) * 1000000.f * 360.f / 65536.f, thr = S->monoTurnDeg; DWORD now = GetTickCount();
  { static uint32_t lastSnap; if (S->snapCount != lastSnap) { lastSnap = S->snapCount; gMonoTurn = true; gMonoUntil = now + 100; }
    if ((int32_t)(S->snapHoldUntil - now) > -100) { gMonoTurn = true; if ((int32_t)(S->snapHoldUntil + 100 - gMonoUntil) > 0) gMonoUntil = S->snapHoldUntil + 100; } }
  if (thr <= 0.f) gMonoTurn = false;
  else if (deg > thr) { gMonoTurn = true; gMonoUntil = now + 120; }
  else if (gMonoTurn && fabsf(gYawRaw) * 1000000.f * 360.f / 65536.f > 2.f) gMonoUntil = now + 60;
  else if (deg < thr * 0.5f && (int32_t)(now - gMonoUntil) > 0) gMonoTurn = false;
  float side = fabsf(S->stick[0][0]), st = S->monoStrafe;
  if (S->walkShare) side = sqrtf(S->stick[0][0] * S->stick[0][0] + S->stick[0][1] * S->stick[0][1]); static bool strafe; static DWORD strafeUntil;
  if (st <= 0.f) strafe = false;
  else if (side > st) { strafe = true; strafeUntil = now + 120; }
  else if (side < st * 0.6f && (int32_t)(now - strafeUntil) > 0) strafe = false;
  bool want2D = S->inRig ? g2DRig : g2D;
  S->syncEyes = (gSync && !want2D && mode == MODE_STEREO) ? 1u : 0u;
  { static int was = -1; if ((int)want2D != was) { if (was >= 0 && g2D != g2DRig) Log("view: %s %s", want2D ? "2D" : "3D", S->inRig ? "in the Rig" : "on foot"); was = want2D; } }
  bool moving = mode == MODE_STEREO && (gMonoTurn || strafe || want2D) && !S->syncEyes;
  static float blend; static DWORD fullSince, lastT; float dt = lastT ? (float)(now - lastT) : 0.f; if (dt > 100.f) dt = 100.f; lastT = now;
  static bool lastWalk; if (moving) lastWalk = strafe;
  blend += moving ? dt / 50.f : -dt / 80.f; (void)lastWalk; if (blend > 1.f) blend = 1.f; if (blend < 0.f) blend = 0.f;
  if (blend < 1.f) fullSince = 0; else if (!fullSince) fullSince = now;
  S->monoBlend = blend;
  bool share = moving && fullSince && now - fullSince >= 60;
  gShowEye[0] = 0; gShowEye[1] = 1;
  if (mode == MODE_STEREO) gMonoAll++;
  if (mode == MODE_STEREO && gEye[0].srv && gEye[1].srv) {
    int stale = gEye[0].seq + 12 < gEye[1].seq ? 0 : (gEye[1].seq + 12 < gEye[0].seq ? 1 : -1);
    if (stale >= 0) { share = true; S->wantEye = (uint32_t)stale + 1; static DWORD tS; if (now - tS > 2000) { tS = now; Log("eye %d fell behind by %d images, asking for it", stale, (int)gEye[1 - stale].seq - (int)gEye[stale].seq); } }
  }
  if (mode == MODE_STEREO && gEye[0].srv && gEye[1].srv) { int dyE = gEye[0].meta.yaw - gEye[1].meta.yaw; while (dyE > 32768) dyE -= 65536; while (dyE < -32768) dyE += 65536;
    if (abs(dyE) > 4 * 65536 / 360) { share = true; static uint32_t nCut; static DWORD tC; nCut++; if (now - tC > 5000) { tC = now; Log("eye images %.0f deg apart (camera cut or sudden swing): both eyes the newest image, %u frames since the last note", abs(dyE) * 360.f / 65536.f, nCut); nCut = 0; } } }
  { static uint32_t lastMode = MODE_SCREEN, seqAt[2]; static bool waitFresh;
    if (mode != lastMode) { if (mode == MODE_STEREO) { waitFresh = true; seqAt[0] = gEye[0].seq; seqAt[1] = gEye[1].seq; } lastMode = mode; }
    if (waitFresh && mode == MODE_STEREO) { if (gEye[0].seq > seqAt[0] + 1 && gEye[1].seq > seqAt[1] + 1) waitFresh = false; else share = true; } }
  if (share && gEye[0].srv && gEye[1].srv) { int n = gEye[1].seq > gEye[0].seq ? 1 : 0;
    static uint32_t lastSeq; static uint32_t nStep, nRep, nSkip, nPaced; static DWORD tLog;
    if (want2D && !gMonoTurn) { int o = 1 - n; if (lastSeq && gEye[o].seq == lastSeq + 1) { n = o; nPaced++; } }
    uint32_t sq = gEye[n].seq; if (lastSeq) { if (sq == lastSeq) nRep++; else if (sq == lastSeq + 1) nStep++; else nSkip++; } lastSeq = sq;
    gShowEye[0] = gShowEye[1] = n; gMonoFrames++; }
  if (mode == MODE_STEREO && gEye[0].srv && gEye[1].srv) {
    static uint32_t nF, nShared, nPair16, nPair25, nSeqOff, nImg, nImg16, nImg25, lastSeq, lastUs; static double maxPair, maxImg; static DWORD tT;
    nF++;
    if (gShowEye[0] == gShowEye[1]) nShared++;
    else { double gap = fabs((double)(int32_t)(gEye[0].meta.us - gEye[1].meta.us)) / 1000.0; if (gap < 2000.0) { if (gap > maxPair) maxPair = gap; if (gap > 16.0) nPair16++; if (gap > 25.0) nPair25++; }
      uint32_t ds = gEye[0].seq > gEye[1].seq ? gEye[0].seq - gEye[1].seq : gEye[1].seq - gEye[0].seq; if (ds != 1) nSeqOff++; }
    int nw = gEye[1].seq > gEye[0].seq ? 1 : 0; const EyeTex& ne = gEye[nw];
    if (ne.seq != lastSeq) { if (lastSeq && ne.seq > lastSeq) { double d = (double)(int32_t)(ne.meta.us - lastUs) / 1000.0 / (double)(ne.seq - lastSeq); nImg++; if (d > maxImg && d < 2000.0) maxImg = d; if (d > 16.0) nImg16++; if (d > 25.0) nImg25++; } lastSeq = ne.seq; lastUs = ne.meta.us; }
    if (now - tT >= 10000) { tT = now; Log("timing: %u headset frames in 3D (%u with one image for both eyes) | eye pair further apart than 16 ms %u, than 25 ms %u, widest %.1f ms, eyes not one image apart %u | new images %u, gap over 16 ms %u, over 25 ms %u, longest %.1f ms",
        nF, nShared, nPair16, nPair25, maxPair, nSeqOff, nImg, nImg16, nImg25, maxImg); nF = nShared = nPair16 = nPair25 = nSeqOff = nImg = nImg16 = nImg25 = 0; maxPair = maxImg = 0; } }
}
static XrPosef LayerPose(const FrameMeta& m) {
  XrPosef p = XP(m.pose);
  if ((int32_t)(S->snapHoldUntil - GetTickCount()) > 0) return p;
  if (S->syncEyes && S->pairStep && gDrawMode == MODE_STEREO) return p;
  int dy = S->gameYaw - m.yaw;
  while (dy > 32768) dy -= 65536; while (dy < -32768) dy += 65536;
  float ang = (dy + gYawAhead) * (6.2831853f / 65536.f) * S->yawComp;
  { float thr = S->monoTurnDeg; if (thr > 0.f) { float deg = fabsf(gYawVel) * 1000000.f * 360.f / 65536.f, k = (thr - deg) / (thr * 0.5f); if (k < 1.f) ang *= k > 0.f ? k : 0.f; } }
  float eyeMax = 0; for (int e = 0; e < 2; e++) { if (S->fov[e].r > eyeMax) eyeMax = S->fov[e].r; if (-S->fov[e].l > eyeMax) eyeMax = -S->fov[e].l; }
  float edge = eyeMax + (m.src.r - m.src.u); if (edge > m.src.r) edge = m.src.r;
  float lim = atanf(edge) - atanf(eyeMax) - 1.5f * 3.14159265f / 180.f; if (lim < 0) lim = 0;
  float wantDeg = fabsf(ang) * 57.2958f; if (wantDeg > gShiftPeak) gShiftPeak = wantDeg;
  gShiftLim = lim * 57.2958f; gShiftAll++; if (fabsf(ang) > lim) gShiftOver++;
  if (ang > lim) ang = lim; if (ang < -lim) ang = -lim;
  {
    static int nT; static char ln[2000]; static int lo; static uint32_t lastSeq; if (fabsf(S->stick[1][0]) > 0.5f && nT < 120) { if (!lo) lo = snprintf(ln, sizeof ln, "turn frames (shift deg, + new image):");
      lo += snprintf(ln + lo, sizeof ln - lo, " %.1f%s", ang * 57.2958f, m.seq != lastSeq ? "+" : ""); lastSeq = m.seq; nT++; if (lo > 1800 || nT % 40 == 0) { Log("%s", ln); lo = 0; } } }
  if (ang == 0.f) return p;
  XrQuaternionf rq{ 0, sinf(ang / 2), 0, cosf(ang / 2) };
  XrVector3f h{ S->head.px, S->head.py, S->head.pz };
  XrVector3f o = QRot(rq, { p.position.x - h.x, p.position.y - h.y, p.position.z - h.z });
  p.position = { h.x + o.x, h.y + o.y, h.z + o.z };
  p.orientation = QMul(rq, p.orientation);
  return p;
}
static XrFovf LayerFov(const XrFovf& f, const EyeTex& t, bool stereo) {
  if (!stereo || !t.srv || t.meta.src.r <= 0 || t.meta.src.u <= 0 || t.meta.src.r <= t.meta.src.u) return f;
  float margin = t.meta.src.r - t.meta.src.u;
  float l = tanf(f.angleLeft) - margin, r = tanf(f.angleRight) + margin;
  if (l < t.meta.src.l) l = t.meta.src.l;
  if (r > t.meta.src.r) r = t.meta.src.r;
  XrFovf o = f; o.angleLeft = atanf(l); o.angleRight = atanf(r);
  return o;
}
static void BuildEyeCache(int e) {
  EyeTex& t = gEye[e];
  static const bool kEyeCache = false;
  if (!kEyeCache || !S || !S->eyeFsr || !psE || !t.srv || t.meta.flat || t.cseq == t.seq) return;
  uint32_t cw = t.w * 3 / 2, ch = t.h * 3 / 2; if (cw > 4096) { ch = ch * 4096 / cw; cw = 4096; }
  if (t.cw != cw || t.ch != ch) {
    if (t.crtv) t.crtv->Release(); if (t.csrv) t.csrv->Release(); if (t.ct) t.ct->Release(); t.crtv = nullptr; t.csrv = nullptr; t.ct = nullptr; t.cw = t.ch = 0;
    D3D11_TEXTURE2D_DESC d{}; d.Width = cw; d.Height = ch; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->CreateTexture2D(&d, 0, &t.ct)) || FAILED(dev->CreateShaderResourceView(t.ct, 0, &t.csrv)) || FAILED(dev->CreateRenderTargetView(t.ct, 0, &t.crtv))) { Log("eye cache %ux%u not available", cw, ch); return; }
    t.cw = cw; t.ch = ch; Log("eye %d cache %ux%u", e, cw, ch);
  }
  CB cb{}; cb.misc[0] = 1.f; cb.misc[3] = 1.f; cb.xh2[2] = S->sharpen; cb.xh2[3] = 1.f;
  D3D11_MAPPED_SUBRESOURCE ms; if (SUCCEEDED(ctx->Map(cbuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) { memcpy(ms.pData, &cb, sizeof cb); ctx->Unmap(cbuf, 0); }
  D3D11_VIEWPORT vp{ 0, 0, (float)cw, (float)ch, 0, 1 }; ctx->RSSetViewports(1, &vp);
  ctx->OMSetRenderTargets(1, &t.crtv, nullptr); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx->VSSetShader(vsh, 0, 0); ctx->PSSetShader(psE, 0, 0); ctx->PSSetConstantBuffers(0, 1, &cbuf); ctx->PSSetSamplers(0, 1, &smp);
  ctx->PSSetShaderResources(0, 1, &t.srv); ctx->Draw(3, 0);
  ID3D11ShaderResourceView* nul = nullptr; ctx->PSSetShaderResources(0, 1, &nul); ctx->OMSetRenderTargets(0, nullptr, nullptr);
  t.cseq = t.seq;
}
static void DrawDark(int e) {
  uint32_t idx; XrSwapchainImageAcquireInfo ai{ XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO }; xrAcquireSwapchainImage(sc[e], &ai, &idx);
  XrSwapchainImageWaitInfo wi{ XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; xrWaitSwapchainImage(sc[e], &wi);
  const float dark[4] = { 0.012f, 0.014f, 0.02f, 1.f }; ctx->ClearRenderTargetView(scRtv[e][idx], dark);
  XrSwapchainImageReleaseInfo ri{ XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO }; xrReleaseSwapchainImage(sc[e], &ri);
}
static void DrawEye(int e, const XrView& v, const XrPosef& rightAim, bool rightValid) {
  uint32_t idx; XrSwapchainImageAcquireInfo ai{ XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
  xrAcquireSwapchainImage(sc[e], &ai, &idx);
  XrSwapchainImageWaitInfo wi{ XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION;
  xrWaitSwapchainImage(sc[e], &wi);

  uint32_t mode = gGridOnly ? MODE_GRID : gDrawMode;
  CB cb{}; cb.xh4[3] = gFsrRadius;
  const EyeTex& t = gEye[mode == MODE_SCREEN ? 0 : gShowEye[e]];
  XrFovf lf = LayerFov(v.fov, t, mode == MODE_STEREO);
  cb.eyeTan[0] = tanf(lf.angleLeft); cb.eyeTan[1] = tanf(lf.angleRight); cb.eyeTan[2] = tanf(lf.angleUp); cb.eyeTan[3] = tanf(lf.angleDown);
  cb.srcTan[0] = t.meta.src.l; cb.srcTan[1] = t.meta.src.r; cb.srcTan[2] = t.meta.src.u; cb.srcTan[3] = t.meta.src.d;
  memcpy(cb.eyeQ, &v.pose.orientation, 16); cb.eyeP[0] = v.pose.position.x; cb.eyeP[1] = v.pose.position.y; cb.eyeP[2] = v.pose.position.z;
  if (mode == MODE_STEREO && t.srv) {
    XrPosef fp = LayerPose(t.meta);
    memcpy(cb.eyeQ, &fp.orientation, 16); cb.eyeP[0] = fp.position.x; cb.eyeP[1] = fp.position.y; cb.eyeP[2] = fp.position.z;
  }
  cb.xhair[0] = S->laserDist > 0 ? S->laserDist : 8.f; cb.xhair[1] = (float)(S->ammoMag < 0 ? 0 : S->ammoMag); cb.xhair[2] = (float)(S->ammoTotal < 0 ? 0 : S->ammoTotal);
  cb.xhair[3] = (mode == MODE_STEREO && S->ammoMag >= 0) ? 1.f : 0.f;
  {
    static double tPrev; static float aimK; static int cap = 0, lastMag = -1; double tn = (double)GetTickCount64(); float dts = tPrev ? (float)((tn - tPrev) / 1000.0) : 0.f; tPrev = tn; if (dts > 0.1f) dts = 0.1f;
    float want = (mode == MODE_STEREO && S->ammoMag >= 0 && S->trigger[0] > 0.5f) ? 1.f : 0.f; aimK += want > 0.5f ? dts / 0.35f : -dts / 0.2f; if (aimK < 0.f) aimK = 0.f; if (aimK > 1.f) aimK = 1.f;
    static float kick; int mag = S->ammoMag; if (mag >= 0) { if (lastMag < 0 || mag > lastMag) cap = mag; else if (mag < lastMag) kick = 1.f; lastMag = mag; }
    kick -= dts / 0.18f; if (kick < 0.f) kick = 0.f;
    cb.xh3[0] = aimK; cb.xh3[1] = (GetTickCount64() / 250) % 2 ? 1.f : 0.f; cb.xh3[2] = 2.0f; cb.xh3[3] = (mag > 0 && cap > 0 && mag * 5 <= cap) ? 1.f : 0.f; cb.xh4[0] = cap > 0 && mag >= 0 ? (float)mag / cap : 0.f; cb.xh4[1] = kick * kick; }
  {
    static uint32_t lastMode = MODE_SCREEN; static ULONGLONG switchAt; ULONGLONG tn = GetTickCount64();
    if (mode != lastMode) { if ((mode == MODE_STEREO || mode == MODE_SCREEN) && (lastMode == MODE_STEREO || lastMode == MODE_SCREEN)) switchAt = tn; lastMode = mode; }
    float k = switchAt ? (float)((LONGLONG)(tn - switchAt) - 80) / 250.f : 1.f; cb.xh4[2] = k < 0.f ? 0.f : (k > 1.f ? 1.f : k); }
  cb.xh2[0] = S->xhLower; cb.xh2[1] = S->xhScale > 0.1f ? S->xhScale : 1.f; cb.xh2[2] = S->sharpen; cb.xh2[3] = mode != MODE_SCREEN ? (mode == MODE_STEREO && S->eyeFsr ? 1.f : 0.f) : (t.meta.flat == 2 ? 0.3f : (t.meta.flat == 1 ? -S->screenSharpen : 0.f));
  XrVector3f c = QRot(gRecenter.orientation, { 0, 0, -3.0f }), xa = QRot(gRecenter.orientation, { ScreenHalfW(), 0, 0 }), ya = QRot(gRecenter.orientation, { 0, kScreenHalfH, 0 });
  cb.scrC[0] = gRecenter.position.x + c.x; cb.scrC[1] = gRecenter.position.y + c.y; cb.scrC[2] = gRecenter.position.z + c.z;
  cb.scrX[0] = xa.x; cb.scrX[1] = xa.y; cb.scrX[2] = xa.z; cb.scrY[0] = ya.x; cb.scrY[1] = ya.y; cb.scrY[2] = ya.z;
  bool ptr = rightValid && (mode == MODE_SCREEN || mode == MODE_STEREO);
  if (ptr) {
    XrVector3f d = QRot(rightAim.orientation, { 0, 0, -1 });
    cb.ptrO[0] = rightAim.position.x; cb.ptrO[1] = rightAim.position.y; cb.ptrO[2] = rightAim.position.z;
    cb.ptrD[0] = d.x; cb.ptrD[1] = d.y; cb.ptrD[2] = d.z;
    cb.cursor[0] = S->ptrU; cb.cursor[1] = S->ptrV; cb.cursor[2] = (float)S->ptrHit;
  }
  bool cached = mode == MODE_STEREO && S->eyeFsr && t.csrv && t.cseq == t.seq;
  if (cached) { cb.xh2[2] = 0.f; cb.xh2[3] = 0.f; }
  bool hasImg = t.srv != nullptr;
  cb.misc[0] = (float)mode; cb.misc[1] = (float)e; cb.misc[2] = ptr ? 1.f : 0.f; cb.misc[3] = hasImg ? 1.f : 0.f;
  D3D11_MAPPED_SUBRESOURCE ms; if (SUCCEEDED(ctx->Map(cbuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) { memcpy(ms.pData, &cb, sizeof cb); ctx->Unmap(cbuf, 0); }
  bool masked = PrepareMask(e, lf);
  D3D11_VIEWPORT vp{ 0, 0, (float)scW[e], (float)scH[e], 0, 1 };
  ctx->RSSetViewports(1, &vp);
  ctx->OMSetRenderTargets(1, &scRtv[e][idx], masked ? gMaskDsv[e] : nullptr);
  ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx->VSSetShader(vsh, 0, 0); ctx->PSSetShader(psh, 0, 0);
  ctx->PSSetConstantBuffers(0, 1, &cbuf); ctx->PSSetSamplers(0, 1, &smp);
  ID3D11ShaderResourceView* srv = cached ? t.csrv : (mode == MODE_SCREEN && (t.meta.flat == 1 || t.meta.flat == 3) && t.msrv && t.mw == t.w && t.mh == t.h) ? t.msrv : t.srv; ctx->PSSetShaderResources(0, 1, &srv);
  ctx->Draw(3, 0);
  ID3D11ShaderResourceView* nul = nullptr; ctx->PSSetShaderResources(0, 1, &nul);
  ctx->OMSetRenderTargets(0, nullptr, nullptr);
  if (masked) ctx->OMSetDepthStencilState(nullptr, 0);
  XrSwapchainImageReleaseInfo ri{ XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
  xrReleaseSwapchainImage(sc[e], &ri);
}

static bool gWeaponLeft, gSticksSwap;
static void HandsLoad() {
  static DWORD at; DWORD now = GetTickCount(); if (at && now - at < 2000) return; at = now | 1;
  wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); wchar_t* sl = wcsrchr(p, L'\\'); if (!sl) return; wcscpy(sl + 1, L"lp3vr-hands.txt");
  char b[256] = {}; if (FILE* f = _wfopen(p, L"r")) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
  _strlwr(b); bool wl = strstr(b, "weapon=left") != nullptr, ss = strstr(b, "sticks=swap") != nullptr;
  static bool told; if (!told || wl != gWeaponLeft || ss != gSticksSwap) { told = true; Log("hands: weapon in the %s hand, sticks and buttons %s", wl ? "left" : "right", ss ? "swapped" : "as usual"); }
  gWeaponLeft = wl; gSticksSwap = ss;
}
static uint32_t SwapBits(uint32_t b, uint32_t x, uint32_t y) { bool bx = (b & x) != 0, by = (b & y) != 0; b &= ~(x | y); if (bx) b |= y; if (by) b |= x; return b; }

static bool FrameLoop() {
  XrFrameWaitInfo fw{ XR_TYPE_FRAME_WAIT_INFO }; XrFrameState fs{ XR_TYPE_FRAME_STATE };
  XRC(xrWaitFrame(sess, &fw, &fs));
  XrFrameBeginInfo fb{ XR_TYPE_FRAME_BEGIN_INFO };
  XRC(xrBeginFrame(sess, &fb));
  XrTime T = fs.predictedDisplayTime;
  gHPeriod = fs.predictedDisplayPeriod / 1000000.0;
  UpdateYawAhead(gHPeriod);

  XrViewLocateInfo li{ XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = T; li.space = spLocal;
  XrViewState vs{ XR_TYPE_VIEW_STATE }; XrView views[2] = { {XR_TYPE_VIEW}, {XR_TYPE_VIEW} }; uint32_t vc = 2;
  XRC(xrLocateViews(sess, &li, &vs, 2, &vc, views));
  bool viewsOk = (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) && (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT);

  XrSpaceLocation hl{ XR_TYPE_SPACE_LOCATION }; xrLocateSpace(spView, spLocal, T, &hl);
  bool focused = gState == XR_SESSION_STATE_FOCUSED;
  XrPosef aim[2]{}, grip[2]{}; bool valid[2]{ false, false };
  if (focused) {
    XrActiveActionSet aas{ aset, XR_NULL_PATH }; XrActionsSyncInfo si{ XR_TYPE_ACTIONS_SYNC_INFO }; si.countActiveActionSets = 1; si.activeActionSets = &aas;
    xrSyncActions(sess, &si);
  }
  for (int h = 0; h < 2; h++) {
    XrSpaceLocation la{ XR_TYPE_SPACE_LOCATION }, lg{ XR_TYPE_SPACE_LOCATION };
    xrLocateSpace(spAim[h], spLocal, T, &la); xrLocateSpace(spGrip[h], spLocal, T, &lg);
    valid[h] = (la.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (la.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
    aim[h] = la.pose; grip[h] = lg.pose;
    if (valid[h] && !gLoggedPose[h]) { gLoggedPose[h] = 1; Log("controller %d: pose arriving", h); }
  }
  uint32_t btn = 0; float stick[2][2]{}, trig[2]{}, sqz[2]{};
  if (focused) {
    if (GetBool(aA)) btn |= BTN_A; if (GetBool(aB)) btn |= BTN_B; if (GetBool(aX)) btn |= BTN_X; if (GetBool(aY)) btn |= BTN_Y; if (GetBool(aMenu)) btn |= BTN_MENU;
    if (GetBoolH(aStickClick, 0)) btn |= BTN_LSTICK; if (GetBoolH(aStickClick, 1)) btn |= BTN_RSTICK;
    for (int h = 0; h < 2; h++) {
      trig[h] = GetFloatH(aTrig, h); sqz[h] = GetFloatH(aSqz, h);
      XrActionStateGetInfo g{ XR_TYPE_ACTION_STATE_GET_INFO }; g.action = aStick; g.subactionPath = hand[h];
      XrActionStateVector2f sv{ XR_TYPE_ACTION_STATE_VECTOR2F }; xrGetActionStateVector2f(sess, &g, &sv);
      if (sv.isActive) { stick[h][0] = sv.currentState.x; stick[h][1] = sv.currentState.y; }
      float amp = S->rumble[gWeaponLeft ? 1 - h : h]; if (amp > 1.f) amp = 1.f;
      static float sentAmp[2]; static double sentAt[2]; double tnow = HNow();
      XrHapticActionInfo hi{ XR_TYPE_HAPTIC_ACTION_INFO }; hi.action = aHaptic; hi.subactionPath = hand[h];
      if (amp > 0.01f) {
        if (fabsf(amp - sentAmp[h]) > 0.1f || tnow - sentAt[h] >= 40.0) {
          XrHapticVibration hv{ XR_TYPE_HAPTIC_VIBRATION }; hv.amplitude = amp; hv.duration = 60000000; hv.frequency = XR_FREQUENCY_UNSPECIFIED;
          xrApplyHapticFeedback(sess, &hi, (XrHapticBaseHeader*)&hv); sentAmp[h] = amp; sentAt[h] = tnow; }
      } else if (sentAmp[h] > 0.f) { xrStopHapticFeedback(sess, &hi); sentAmp[h] = 0.f; }
    }
  }
  HandsLoad();
  if (gWeaponLeft) { std::swap(aim[0], aim[1]); std::swap(grip[0], grip[1]); std::swap(valid[0], valid[1]); std::swap(trig[0], trig[1]); std::swap(sqz[0], sqz[1]); }
  if (gSticksSwap) { std::swap(stick[0][0], stick[1][0]); std::swap(stick[0][1], stick[1][1]); btn = SwapBits(SwapBits(SwapBits(btn, BTN_LSTICK, BTN_RSTICK), BTN_A, BTN_X), BTN_B, BTN_Y); }
  { int sw = SyncToggle(btn);
    if (sw && focused) { XrHapticActionInfo hi{ XR_TYPE_HAPTIC_ACTION_INFO }; hi.action = aHaptic; hi.subactionPath = hand[0];
      XrHapticVibration hv{ XR_TYPE_HAPTIC_VIBRATION }; hv.amplitude = 0.8f; hv.duration = sw == 1 ? 300000000 : 60000000; hv.frequency = XR_FREQUENCY_UNSPECIFIED;
      xrApplyHapticFeedback(sess, &hi, (XrHapticBaseHeader*)&hv); } }
  { int sw = View2DToggle(btn);
    if (sw && focused) { XrHapticActionInfo hi{ XR_TYPE_HAPTIC_ACTION_INFO }; hi.action = aHaptic; hi.subactionPath = hand[0];
      XrHapticVibration hv{ XR_TYPE_HAPTIC_VIBRATION }; hv.amplitude = 0.8f; hv.duration = sw == 1 ? 300000000 : 60000000; hv.frequency = XR_FREQUENCY_UNSPECIFIED;
      xrApplyHapticFeedback(sess, &hi, (XrHapticBaseHeader*)&hv); } }
  bool both = (btn & BTN_LSTICK) && (btn & BTN_RSTICK);
  static bool firstCenter = true;
  if ((hl.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) && firstCenter && focused) { DoRecenter(hl.pose); firstCenter = false; }
  if (both && !gBothHeld) { gBothHeld = true; gBothSince = GetTickCount(); DoRecenter(hl.pose); }
  if (!both) gBothHeld = false;
  static uint32_t seenReq; if (S->recenterReq != seenReq) { seenReq = S->recenterReq; DoRecenter(hl.pose); }

  float pu = 0, pv = 0; uint32_t phit = 0;
  if (valid[1]) {
    XrVector3f d = QRot(aim[1].orientation, { 0, 0, -1 });
    XrQuaternionf inv = QConj(gRecenter.orientation);
    XrVector3f o = QRot(inv, { aim[1].position.x - gRecenter.position.x, aim[1].position.y - gRecenter.position.y, aim[1].position.z - gRecenter.position.z });
    XrVector3f dd = QRot(inv, d);
    if (dd.z < -1e-3f) { float k = (-3.0f - o.z) / dd.z; float x = o.x + dd.x * k, y = o.y + dd.y * k;
      pu = x / ScreenHalfW() * 0.5f + 0.5f; pv = -y / kScreenHalfH * 0.5f + 0.5f; phit = (pu >= 0 && pu <= 1 && pv >= 0 && pv <= 1) ? 1 : 0; }
  }

  S->poseSeq++; MemoryBarrier();
  S->head = VP(hl.pose); S->headRel = VP(ToRel(hl.pose));
  for (int e = 0; e < 2; e++) {
    S->view[e] = VP(views[e].pose); S->viewRel[e] = VP(ToRel(views[e].pose));
    S->fov[e] = { tanf(views[e].fov.angleLeft), tanf(views[e].fov.angleRight), tanf(views[e].fov.angleUp), tanf(views[e].fov.angleDown) };
    if (e == 1) { static DWORD lastGeo; if (!lastGeo || GetTickCount() - lastGeo > 60000) { lastGeo = GetTickCount() | 1;
      const XrPosef& a = views[0].pose; const XrPosef& b = views[1].pose; float dx = b.position.x - a.position.x, dy = b.position.y - a.position.y, dz = b.position.z - a.position.z;
      float dq = fabsf(a.orientation.x * b.orientation.x + a.orientation.y * b.orientation.y + a.orientation.z * b.orientation.z + a.orientation.w * b.orientation.w); if (dq > 1.f) dq = 1.f;
      const float r2d = 57.29578f; Log("eye geometry: distance %.1f mm, eyes turned %.2f deg apart | left eye L %.1f R %.1f U %.1f D %.1f | right eye L %.1f R %.1f U %.1f D %.1f | head height %.2f m", sqrtf(dx * dx + dy * dy + dz * dz) * 1000.f, 2.f * acosf(dq) * r2d,
        views[0].fov.angleLeft * r2d, views[0].fov.angleRight * r2d, views[0].fov.angleUp * r2d, views[0].fov.angleDown * r2d, views[1].fov.angleLeft * r2d, views[1].fov.angleRight * r2d, views[1].fov.angleUp * r2d, views[1].fov.angleDown * r2d, hl.pose.position.y); } }
    S->aimRaw[e] = VP(aim[e]); S->aimRel[e] = VP(ToRel(aim[e])); S->gripRel[e] = VP(ToRel(grip[e])); S->ctrlValid[e] = valid[e];
    S->stick[e][0] = stick[e][0]; S->stick[e][1] = stick[e][1]; S->trigger[e] = trig[e]; S->squeeze[e] = sqz[e];
  }
  S->buttons = btn; S->ptrU = pu; S->ptrV = pv; S->ptrHit = phit; S->sessionState = (uint32_t)gState;
  MemoryBarrier(); S->poseSeq++;
  S->hostBeat++; S->xrFrames++;
  if (gFrameEvt) SetEvent(gFrameEvt);

  XrCompositionLayerProjectionView pv2[2]; XrCompositionLayerProjection layer{ XR_TYPE_COMPOSITION_LAYER_PROJECTION };
  const XrCompositionLayerBaseHeader* layers[1] = { (XrCompositionLayerBaseHeader*)&layer };
  uint32_t lc = 0;
  bool noGameYet = !gGridOnly && !gEye[0].srv && !gEye[1].srv;
  if ((fs.shouldRender || noGameYet) && viewsOk) {
    GpuMark(0);
    double hu = HNow();
    UpdateDrawMode();
    bool pairMode = S && S->syncEyes && gDrawMode == MODE_STEREO && S->pairStep, pairWait = false;
    if (pairMode) { static uint32_t lastPair, nNew, nAll; static DWORD tW; nAll++;
      UploadEye(0, 0xffffffffu, true); UploadEye(1, 0xffffffffu, true);
      { static uint32_t nWait, nGot, prevBegun; static double waitMs; static DWORD tWl, probeAt; static int score; uint32_t begun = S->pairBegun; bool old = begun == prevBegun; prevBegun = begun;
        static const bool kPairWait = false;
        if (kPairWait && begun && old && begun != S->pairStep && begun != lastPair && (score > -6 || GetTickCount() - probeAt > 1000)) { nWait++; double w0 = HNow();
          while (S->pairStep != begun && HNow() - w0 < 4.0) YieldProcessor();
          waitMs += HNow() - w0; if (S->pairStep == begun) { nGot++; if (score < 10) score++; } else { score = score > -10 ? score - 1 : -10; probeAt = GetTickCount(); } }
        if (GetTickCount() - tWl > 10000) { tWl = GetTickCount(); if (nWait) Log("pair wait: %u times, the pair came in time %u times, %.2f ms waited on average", nWait, nGot, waitMs / nWait); nWait = nGot = 0; waitMs = 0; } }
      uint32_t st = S->pairStep; MemoryBarrier(); uint32_t so = S->pairStepOld, o0 = S->pairSlotOld[0], o1 = S->pairSlotOld[1], p0 = S->pairSlot[0], p1 = S->pairSlot[1]; MemoryBarrier();
      static uint32_t nOld; uint32_t tk = st; bool stable = S->pairStep == st;
      if (stable && so && lastPair && (int32_t)(so - lastPair) > 0) { tk = so; p0 = o0; p1 = o1; nOld++; }
      if (tk != lastPair && stable && !gCopyPend[0] && !gCopyPend[1]) {
        static ID3D11Texture2D* stg[2]; static ID3D11Query* mq; static uint32_t nSwap, nBad, nUnread;
        if (!stg[0]) { D3D11_TEXTURE2D_DESC d{}; d.Width = d.Height = 1; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
          for (auto& x : stg) dev->CreateTexture2D(&d, 0, &x); D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 }; dev->CreateQuery(&qd, &mq); }
        int mk[2] = { -1, -1 }; uint32_t ps[2] = { p0, p1 }; bool canRead = stg[0] && stg[1] && mq;
        for (int e = 0; e < 2 && canRead; e++) { if (ps[e] >= LP3VR_SLOTS || !gEye[e].sh[ps[e]] || gEye[e].shGen != S->gpuGen) { canRead = false; break; }
          const FrameMeta& fm = S->meta[e][ps[e]]; if (fm.w < 8 || fm.h < 8) { canRead = false; break; }
          D3D11_BOX b{ 3, fm.h - 5, 0, 4, fm.h - 4, 1 }; ctx->CopySubresourceRegion(stg[e], 0, 0, 0, 0, gEye[e].sh[ps[e]], 0, &b); }
        if (canRead) { ctx->End(mq); for (int n = 0; ctx->GetData(mq, nullptr, 0, 0) == S_FALSE && n < 200000; n++) YieldProcessor();
          for (int e = 0; e < 2; e++) { D3D11_MAPPED_SUBRESOURCE ms; if (SUCCEEDED(ctx->Map(stg[e], 0, D3D11_MAP_READ, 0, &ms))) { uint32_t px = *(uint32_t*)ms.pData; ctx->Unmap(stg[e], 0);
            int r = (px >> 16) & 255, g = (px >> 8) & 255, bl = px & 255; int gq = (g + 42) / 85, gd = g - gq * 85; if (gd < 0) gd = -gd;
            if (bl >= 186 && bl <= 214 && (r <= 14 || r >= 241) && gd <= 12) mk[e] = ((r > 128 ? 1 : 0) << 2) | (gq & 3); } } }
        bool bad = false, swap = false;
        if (mk[0] >= 0 && mk[1] >= 0) { int ds = ((mk[1] & 3) - (mk[0] & 3)) & 3;
          if ((mk[0] >> 2) == (mk[1] >> 2) || (ds != 1 && ds != 3)) bad = true; else if ((mk[0] >> 2) == 1) swap = true; } else nUnread++;
        if (bad) nBad++;
        else { UploadEye(0, p0); UploadEye(1, p1); nNew++;
          if (swap) { nSwap++; std::swap(gEye[0].t, gEye[1].t); std::swap(gEye[0].srv, gEye[1].srv); std::swap(gEye[0].meta, gEye[1].meta); } }
        lastPair = tk; S->pairTaken = tk;
        static DWORD tM; if (GetTickCount() - tM > 10000) { tM = GetTickCount(); Log("eye marks of the pairs: %u swapped, %u left out (same eye twice or not neighbouring pictures), %u not readable | taken from the queue: %u", nSwap, nBad, nUnread, nOld); nSwap = nBad = nUnread = 0; nOld = 0; } }
      pairWait = true;
      DWORD nw = GetTickCount(); if (nw - tW > 10000) { tW = nw; Log("both eyes per step: %u headset frames, %u new pairs taken", nAll, nNew); nAll = nNew = 0; } }
    else if (S && S->syncEyes && gDrawMode == MODE_STEREO) { uint32_t l0 = S->latest[0], l1 = S->latest[1]; if (l0 < LP3VR_SLOTS && l1 < LP3VR_SLOTS) { uint32_t a = S->meta[0][l0].step, b = S->meta[1][l1].step; pairWait = a && b && a != b; } }
    for (int e = 0; e < 2; e++) if (!gGridOnly && !pairWait) { if (e == 0 && gDrawMode == MODE_SCREEN && gHoldEye0) continue; UploadEye(e); }
    double hd = HNow(); gHUpload += hd - hu; GpuMark(1);
    if (!gGridOnly && !gEye[0].srv && !gEye[1].srv) {
      for (int e = 0; e < 2; e++) { DrawDark(e); pv2[e] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW }; pv2[e].pose = views[e].pose; pv2[e].fov = views[e].fov;
        pv2[e].subImage.swapchain = sc[e]; pv2[e].subImage.imageRect = { {0, 0}, {(int32_t)scW[e], (int32_t)scH[e]} }; }
      static bool told; if (!told) { told = true; Log("dark room until the first picture of the game (headset asks for pictures: %d)", (int)fs.shouldRender); }
      GpuMark(2); layer.space = spLocal; layer.viewCount = 2; layer.views = pv2; lc = 1;
    } else {
    if (!gGridOnly) for (int e = 0; e < 2; e++) BuildEyeCache(e);
    uint32_t mode = gGridOnly ? MODE_GRID : gDrawMode;
    PickEyes(mode);
    for (int e = 0; e < 2; e++) {
      DrawEye(e, views[e], aim[1], valid[1]);
      XrPosef pose = views[e].pose;
      const EyeTex& shown = gEye[gShowEye[e]]; if (mode == MODE_STEREO && shown.srv) pose = LayerPose(shown.meta);
      pv2[e] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW }; pv2[e].pose = pose; pv2[e].fov = LayerFov(views[e].fov, shown, mode == MODE_STEREO);
      pv2[e].subImage.swapchain = sc[e]; pv2[e].subImage.imageRect = { {0, 0}, {(int32_t)scW[e], (int32_t)scH[e]} };
    }
    gHDraw += HNow() - hd; gHN++; GpuMark(2);
    layer.space = spLocal; layer.viewCount = 2; layer.views = pv2;
    lc = 1;
    }
  }
  XrFrameEndInfo fe{ XR_TYPE_FRAME_END_INFO }; fe.displayTime = T; fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE; fe.layerCount = lc; fe.layers = layers;
  XRC(xrEndFrame(sess, &fe));
  return true;
}

struct GpuSet { ID3D11Query* dis = nullptr; ID3D11Query* ts[3] = {}; bool used = false; };
static GpuSet gGpu[6]; static int gGpuCur; static double gGpuUp, gGpuDraw; static int gGpuN;
static void GpuMark(int k) {
  GpuSet& s = gGpu[gGpuCur];
  if (!s.dis) { D3D11_QUERY_DESC d{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }; dev->CreateQuery(&d, &s.dis); d.Query = D3D11_QUERY_TIMESTAMP; for (auto& q : s.ts) dev->CreateQuery(&d, &q); }
  if (!s.dis) return;
  if (k == 0) {
    if (s.used) { D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{}; UINT64 a = 0, b = 0, c = 0;
      if (ctx->GetData(s.dis, &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && !dj.Disjoint && ctx->GetData(s.ts[0], &a, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && ctx->GetData(s.ts[1], &b, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && ctx->GetData(s.ts[2], &c, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && dj.Frequency) {
        gGpuUp += (double)(b - a) * 1000.0 / dj.Frequency; gGpuDraw += (double)(c - b) * 1000.0 / dj.Frequency; gGpuN++; } }
    ctx->Begin(s.dis); ctx->End(s.ts[0]); s.used = true;
  } else if (k == 1) ctx->End(s.ts[1]);
  else { ctx->End(s.ts[2]); ctx->End(s.dis); gGpuCur = (gGpuCur + 1) % 6; }
}
static bool PumpEvents(bool* quit) {
  XrEventDataBuffer ev{ XR_TYPE_EVENT_DATA_BUFFER };
  while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
    if (ev.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED && sess) {
      for (int h = 0; h < 2; h++) { XrInteractionProfileState ps{ XR_TYPE_INTERACTION_PROFILE_STATE }; if (xrGetCurrentInteractionProfile(sess, hand[h], &ps) == XR_SUCCESS) { char buf[XR_MAX_PATH_LENGTH] = {}; uint32_t n = 0; if (ps.interactionProfile) xrPathToString(inst, ps.interactionProfile, sizeof buf, &n, buf); Log("controller %s: %s", h ? "right" : "left", ps.interactionProfile ? buf : "none"); } } }
    if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      auto* s = (XrEventDataSessionStateChanged*)&ev;
      gState = s->state; Log("session state %d", (int)gState);
      if (gState == XR_SESSION_STATE_READY) { XrSessionBeginInfo bi{ XR_TYPE_SESSION_BEGIN_INFO }; bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; XRC(xrBeginSession(sess, &bi)); gRunning = true; }
      else if (gState == XR_SESSION_STATE_STOPPING) { xrEndSession(sess); gRunning = false; }
      else if (gState == XR_SESSION_STATE_EXITING || gState == XR_SESSION_STATE_LOSS_PENDING) { *quit = true; }
    } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) { *quit = true; }
    else if (ev.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) { auto* rc = (XrEventDataDisplayRefreshRateChangedFB*)&ev; S->refreshNow = rc->toDisplayRefreshRate; Log("refresh rate now %.1f Hz (was %.1f)", rc->toDisplayRefreshRate, rc->fromDisplayRefreshRate); }
    else if (ev.type == XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR && gMaskOn) { auto* mc = (XrEventDataVisibilityMaskChangedKHR*)&ev; if (mc->viewIndex < 2) LoadMask((int)mc->viewIndex); }
    ev = { XR_TYPE_EVENT_DATA_BUFFER };
  }
  UpdateRefresh();
  return true;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmd, int) {
  wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH); wchar_t* sl = wcsrchr(path, L'\\'); if (sl) sl[1] = 0;
  wchar_t lp[MAX_PATH], la[MAX_PATH]; DWORD ln = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
  bool probe = strstr(cmd, "--probe") != nullptr;
  if (ln && ln < MAX_PATH) { swprintf(lp, MAX_PATH, L"%s\\LP3VR", la); CreateDirectoryW(lp, nullptr); swprintf(lp, MAX_PATH, probe ? L"%s\\LP3VR\\lp3vr-probe.log" : L"%s\\LP3VR\\lp3vr-host.log", la); } else swprintf(lp, MAX_PATH, probe ? L"%slp3vr-probe.log" : L"%slp3vr-host.log", path);
  gLog = _wfopen(lp, L"w");
  { wchar_t sw[MAX_PATH]; swprintf(sw, MAX_PATH, L"%slp3vr-mockxr.txt", path); if (FILE* f = _wfopen(sw, L"r")) { wchar_t js[MAX_PATH] = {};
      if (fgetws(js, MAX_PATH, f)) { size_t n = wcslen(js); while (n && (js[n - 1] == L'\n' || js[n - 1] == L'\r' || js[n - 1] == L' ')) js[--n] = 0;
        if (n) { SetEnvironmentVariableW(L"XR_RUNTIME_JSON", js); Log("TEST HEADSET: OpenXR runtime from %ls", js); } }
      fclose(f); } }
  if (!probe) { struct PPTS { ULONG Version, ControlMask, StateMask; } st{ 1, 0x1 | 0x4, 0 };
    typedef BOOL(WINAPI* SetPI)(HANDLE, int, LPVOID, DWORD); auto f = (SetPI)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    BOOL ok = f ? f(GetCurrentProcess(), 4, &st, sizeof st) : FALSE; Log("power throttling off: %d", (int)ok); }
  if (probe) { int rc = ProbeHeadset(); Log("probe done: %d", rc); if (gLog) fclose(gLog); return rc; }
  gGridOnly = strstr(cmd, "--grid") != nullptr;
  DWORD parentPid = 0; const char* pp = strstr(cmd, "--parent="); if (pp) parentPid = strtoul(pp + 9, nullptr, 10);
  HANDLE parent = parentPid ? OpenProcess(SYNCHRONIZE, FALSE, parentPid) : nullptr; gParent = parent;
  Log("lp3vr-host start grid=%d parent=%lu", gGridOnly, parentPid);
  HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, LP3VR_MAP_SIZE, LP3VR_MAP_NAME);
  if (!map) { Log("mapping failed %lu", GetLastError()); return 1; }
  gBase = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0); S = (Shared*)gBase;
  gFrameEvt = CreateEventW(nullptr, FALSE, FALSE, LP3VR_FRAME_EVENT);
  if (!S) { Log("map view failed %lu", GetLastError()); return 1; }
  S->magic = LP3VR_MAGIC; S->hostPid = GetCurrentProcessId();
  S->reading[0] = S->reading[1] = 0xffffffff; S->gpuFail = 0;
  if (S->latest[0] == 0 && S->meta[0][0].seq == 0) S->latest[0] = S->latest[1] = 0xffffffff;

  DWORD end = gGridOnly && strstr(cmd, "--seconds=") ? GetTickCount() + 1000 * strtoul(strstr(cmd, "--seconds=") + 10, nullptr, 10) : 0;
  if (!InitXr()) { Log("OpenXR init failed; the game keeps running flat"); return 2; }
  Log("OpenXR fully initialized");
  bool quit = false; DWORD last = GetTickCount();
  while (!quit) {
    PumpEvents(&quit);
    if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) {
      Log("game exited");
      wchar_t ini[MAX_PATH], sv[MAX_PATH], eng[MAX_PATH], esv[MAX_PATH];
      if (SettingsPaths(ini, sv, eng, esv)) {
        if (GetFileAttributesW(sv) != INVALID_FILE_ATTRIBUTES) { BOOL ok = CopyFileW(sv, ini, FALSE); Log("player settings restored: %d", ok); if (ok) DeleteFileW(sv); }
        if (GetFileAttributesW(esv) != INVALID_FILE_ATTRIBUTES) { BOOL ok = CopyFileW(esv, eng, FALSE); Log("player engine settings restored: %d", ok); if (ok) DeleteFileW(esv); }
      }
      break;
    }
    if (end && GetTickCount() > end) { Log("seconds elapsed"); break; }
    if (gRunning) { if (!FrameLoop()) { Log("frame loop failed"); break; } }
    else Sleep(50);
    if (GetTickCount() - last > 10000) { last = GetTickCount(); Log("alive: state %d frames %u ctrl %u/%u | headset %.1f Hz, upload %.1f ms, draw %.1f ms | GPU: upload %.2f ms, both eyes %.2f ms (%d frames)", (int)gState, S->xrFrames, S->ctrlValid[0], S->ctrlValid[1], gHPeriod > 0 ? 1000.0 / gHPeriod : 0.0, gHN ? gHUpload / gHN : 0.0, gHN ? gHDraw / gHN : 0.0, gGpuN ? gGpuUp / gGpuN : 0.0, gGpuN ? gGpuDraw / gGpuN : 0.0, gGpuN); gHUpload = gHDraw = 0; gHN = 0; gGpuUp = gGpuDraw = 0; gGpuN = 0; }
  }
  if (sess) { if (gRunning) xrRequestExitSession(sess); xrDestroySession(sess); }
  if (inst) xrDestroyInstance(inst);
  Log("exit");
  return 0;
}

