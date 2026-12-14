#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <array>
#include <d3d9.h>
#include <d3dcompiler.h>
#include "MinHook.h"

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "d3dcompiler.lib")

// Адреса памяти GTA SA 1.0 US
constexpr uintptr_t ADDR_D3D9_DEVICE = 0xC97C28;
constexpr uintptr_t ADDR_SCENE_RWCAMERA = 0xC1703C;
constexpr uintptr_t ADDR_TIMECYCLE_UPDATE = 0x561760;
constexpr uintptr_t ADDR_CLOUDS_RENDER = 0x713950;

struct CVector
{
    float x, y, z;
};

struct RwMatrix
{
    CVector right;
    uint32_t flags;
    CVector up;
    uint32_t pad1;
    CVector at;
    uint32_t pad2;
    CVector pos;
    uint32_t pad3;
};

struct CColourSet
{
    float m_fAmbientRed, m_fAmbientGreen, m_fAmbientBlue;
    float m_fAmbientRed_Obj, m_fAmbientGreen_Obj, m_fAmbientBlue_Obj;
    float m_fDirectionalRed, m_fDirectionalGreen, m_fDirectionalBlue;
    unsigned short m_nSkyTopRed, m_nSkyTopGreen, m_nSkyTopBlue;
    unsigned short m_nSkyBottomRed, m_nSkyBottomGreen, m_nSkyBottomBlue;
    unsigned short m_nSunCoreRed, m_nSunCoreGreen, m_nSunCoreBlue;
    unsigned short m_nSunCoronaRed, m_nSunCoronaGreen, m_nSunCoronaBlue;
    float m_fSunSize;
    float m_fSpriteSize;
    float m_fSpriteBrightness;
    unsigned short m_nShadowStrength, m_nLightShadowStrength, m_nPoleShadowStrength;
    float m_fFarClip;
    float m_fFogStart;
    float m_fLightsOnGroundBrightness;
    unsigned short m_nLowCloudsRed, m_nLowCloudsGreen, m_nLowCloudsBlue;
    unsigned short m_nFluffyCloudsBottomRed, m_nFluffyCloudsBottomGreen, m_nFluffyCloudsBottomBlue;
    float m_fWaterRed, m_fWaterGreen, m_fWaterBlue, m_fWaterAlpha;
    float m_fPostFx1Red, m_fPostFx1Green, m_fPostFx1Blue, m_fPostFx1Alpha;
    float m_fPostFx2Red, m_fPostFx2Green, m_fPostFx2Blue, m_fPostFx2Alpha;
    float m_fCloudAlpha;
    unsigned int m_nHighLightMinIntensity;
    unsigned short m_nWaterFogAlpha;
    float m_fIllumination;
    float m_fLodDistMult;
};
static_assert(sizeof(CColourSet) == 0xAC, "Invalid CColourSet size");

inline CColourSet &CurrentColours = *(CColourSet *)0xB7C4A0;
inline uint32_t &TimeInMs = *(uint32_t *)0xB7CB84;
inline float &CameraFOV = *(float *)0x8D5038;

IDirect3DVertexShader9 *g_pSkyVS = nullptr;
IDirect3DPixelShader9 *g_pSkyPS = nullptr;
IDirect3DTexture9 *g_pNoiseTex = nullptr;
IDirect3DCubeTexture9 *g_pSkyCube = nullptr;

struct SkyVertex3D
{
    float x, y, z;
};

typedef void(__cdecl *VoidFunc_t)();
VoidFunc_t oTimeCycleUpdate = nullptr;
VoidFunc_t oCloudsRender = nullptr;

inline RwMatrix *GetActiveRwCameraMatrix()
{
    uintptr_t rwCam = *reinterpret_cast<uintptr_t *>(ADDR_SCENE_RWCAMERA);
    if (!rwCam)
        return nullptr;
    uintptr_t rwFrame = *reinterpret_cast<uintptr_t *>(rwCam + 0x04);
    if (!rwFrame)
        return nullptr;
    return reinterpret_cast<RwMatrix *>(rwFrame + 0x50);
}

// 1. Генерация бесшовной 256x256 текстуры шума (D3DPOOL_MANAGED переживает Alt+Tab)
void CreateNoiseTexture(IDirect3DDevice9 *device)
{
    constexpr int SIZE = 256;
    if (FAILED(device->CreateTexture(SIZE, SIZE, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_pNoiseTex, nullptr)))
    {
        return;
    }

    auto hashGrid = [](int x, int y, int period, uint32_t seed) -> float
    {
        x = (x % period + period) % period;
        y = (y % period + period) % period;
        uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
        n = (n ^ (n >> 13)) * 1274126177u;
        return static_cast<float>((n ^ (n >> 16)) & 0xFFFF) / 65535.0f;
    };

    auto valueNoiseTile = [&](float u, float v, int period, uint32_t seed) -> float
    {
        float fx = u * period;
        float fy = v * period;
        int ix = static_cast<int>(std::floor(fx));
        int iy = static_cast<int>(std::floor(fy));
        float tx = fx - ix;
        float ty = fy - iy;
        tx = tx * tx * (3.0f - 2.0f * tx);
        ty = ty * ty * (3.0f - 2.0f * ty);

        float a = hashGrid(ix, iy, period, seed);
        float b = hashGrid(ix + 1, iy, period, seed);
        float c = hashGrid(ix, iy + 1, period, seed);
        float d = hashGrid(ix + 1, iy + 1, period, seed);

        return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
    };

    D3DLOCKED_RECT lr;
    if (SUCCEEDED(g_pNoiseTex->LockRect(0, &lr, nullptr, 0)))
    {
        uint8_t *pBits = static_cast<uint8_t *>(lr.pBits);
        for (int y = 0; y < SIZE; ++y)
        {
            uint32_t *row = reinterpret_cast<uint32_t *>(pBits + y * lr.Pitch);
            float v = static_cast<float>(y) / SIZE;
            for (int x = 0; x < SIZE; ++x)
            {
                float u = static_cast<float>(x) / SIZE;
                float fbm1 = valueNoiseTile(u, v, 8, 1) * 0.55f + valueNoiseTile(u, v, 16, 2) * 0.30f + valueNoiseTile(u, v, 32, 3) * 0.15f;
                float fbm2 = valueNoiseTile(u, v, 12, 7) * 0.55f + valueNoiseTile(u, v, 24, 8) * 0.30f + valueNoiseTile(u, v, 48, 9) * 0.15f;

                uint8_t r = static_cast<uint8_t>(fbm1 * 255.0f);
                uint8_t g = static_cast<uint8_t>(fbm2 * 255.0f);
                row[x] = (0xFFu << 24) | (r << 16) | (g << 8);
            }
        }
        g_pNoiseTex->UnlockRect(0);
    }
}

// 2. Однократное запекание статики (градиент + звезды + Млечный Путь + луна) в Cubemap 512x512 (D3DPOOL_MANAGED)
void BakeStaticSkyCubemap(IDirect3DDevice9 *device)
{
    constexpr int CUBE_SIZE = 1024;
    if (FAILED(device->CreateCubeTexture(CUBE_SIZE, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_pSkyCube, nullptr)))
    {
        return;
    }

    // Временный RenderTarget для мгновенного запекания граней на GPU за < 2 мс
    IDirect3DTexture9 *pTempRT = nullptr;
    IDirect3DSurface9 *pTempSurf = nullptr;
    IDirect3DSurface9 *pSysMemSurf = nullptr;
    IDirect3DPixelShader9 *pBakePS = nullptr;

    if (FAILED(device->CreateTexture(CUBE_SIZE, CUBE_SIZE, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &pTempRT, nullptr)))
        return;
    if (FAILED(device->CreateOffscreenPlainSurface(CUBE_SIZE, CUBE_SIZE, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &pSysMemSurf, nullptr)))
    {
        pTempRT->Release();
        return;
    }
    pTempRT->GetSurfaceLevel(0, &pTempSurf);

    const char *bakePsCode = R"(
        sampler2D NoiseMap : register(s0);
        float4 FaceRight   : register(c0);
        float4 FaceUp      : register(c1);
        float4 FaceForward : register(c2);

        struct PS_IN { float2 uv : TEXCOORD0; };

        float hash21(float2 p) {
            p = frac(p * float2(123.34, 456.21));
            p += dot(p, p + 45.32);
            return frac(p.x * p.y);
        }

        float2 hash22(float2 p) {
            float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
            p3 += dot(p3, p3.yzx + 33.33);
            return frac((p3.xx + p3.yz) * p3.zy);
        }

        float hash31(float3 p) {
            p = frac(p * 0.1031);
            p += dot(p, p.yzx + 33.33);
            return frac((p.x + p.y) * p.z);
        }

        float3 starLayer(float2 uv, float scale, float seed) {
            float2 grid = uv * scale;
            float2 id = floor(grid);
            float2 gv = frac(grid) - 0.5;

            float prob = hash21(id + seed * 13.7);
            if (prob < 0.965) return float3(0.0, 0.0, 0.0);

            float2 rnd = hash22(id + seed);
            float2 offset = (rnd - 0.5) * 0.65;
            float d = length(gv - offset);

            float brightness = smoothstep(0.965, 1.0, prob);
            float radius = lerp(0.04, 0.12, brightness);
            float star = smoothstep(radius, 0.0, d);
            star = star * star * (0.4 + brightness * 1.4);

            float3 col = lerp(float3(0.75, 0.85, 1.0), float3(1.0, 0.92, 0.80), rnd.y);
            return col * star;
        }

        float3 realisticStars(float3 dir) {
            float2 skyUV = dir.xy / (dir.z + 0.65);
            float3 s = starLayer(skyUV, 26.0, 1.0);
            s += starLayer(skyUV + float2(13.4, 7.1), 52.0, 2.0) * 0.65;
            return s * smoothstep(0.04, 0.35, dir.z);
        }

        float3 milkyWay(float3 dir) {
            if (dir.z <= 0.02) return float3(0.0, 0.0, 0.0);

            float3 gDir = dir;
            gDir.xz = float2(dir.x * 0.64 - dir.z * 0.77, dir.x * 0.77 + dir.z * 0.64);
            gDir.xy = float2(gDir.x * 0.85 - gDir.y * 0.52, gDir.x * 0.52 + gDir.y * 0.85);

            if (abs(gDir.z) > 0.45) return float3(0.0, 0.0, 0.0);

            float2 galUV = float2(gDir.x + gDir.y * 0.7, gDir.z * 1.6 + gDir.y * 0.5);
            float3 noiseSample  = tex2Dlod(NoiseMap, float4(galUV * 0.35, 0.0, 0.0)).rgb;
            float3 detailSample = tex2Dlod(NoiseMap, float4(galUV * 0.85 + float2(0.37, 0.61), 0.0, 0.0)).rgb;


            float wave = (noiseSample.r - 0.5) * 0.14;
            float bandDist = abs(gDir.z + wave);

            float outerMask = exp(-bandDist * bandDist * 28.0);
            float innerMask = exp(-bandDist * bandDist * 95.0);
            if (outerMask < 0.004) return float3(0.0, 0.0, 0.0);

            float smoothCloud = lerp(noiseSample.r, detailSample.g, 0.35);

            float riftDist = abs(gDir.z + wave + (detailSample.r - 0.5) * 0.07);
            float dustLane = smoothstep(0.0, 0.055, riftDist);
            float riftFactor = lerp(0.45, 1.0, saturate(dustLane + (1.0 - detailSample.g) * 0.35));

            float microStars = smoothstep(0.955, 1.0, hash31(floor(gDir * 480.0))) * innerMask;
            float fineDust   = smoothstep(0.920, 1.0, hash31(floor(gDir * 820.0))) * outerMask * 0.45;

            float3 colHalo = float3(0.05, 0.09, 0.18) * outerMask * (0.6 + smoothCloud * 0.6);
float3 colCore = float3(0.24, 0.19, 0.15) * innerMask * smoothCloud * 1.4;
float3 colTint = float3(0.14, 0.08, 0.18) * innerMask * smoothstep(0.55, 0.85, detailSample.g) * 0.5;
float3 mw = (colHalo + colCore + colTint) * riftFactor;
mw += float3(0.65, 0.72, 0.85) * (microStars + fineDust) * riftFactor * 0.55;
return mw * smoothstep(0.06, 0.40, dir.z) * 0.85;
}

        // Сглаживание 4x (RGSS) только для резких деталей: звёзд и диска луны
        float3 sampleSharpDetails(float3 rayDir, float3 moonVec, float craters) {
            if (rayDir.z <= 0.02) return float3(0.0, 0.0, 0.0);

            float3 res = realisticStars(rayDir);
            float moonDot = max(dot(rayDir, moonVec), 0.0);
            float moonDisc = smoothstep(0.9991, 0.9995, moonDot);
            res += float3(0.88, 0.92, 1.00) * moonDisc * (1.05 - craters);
            return res;
        }

        float4 main(PS_IN input) : COLOR {
            float texel = 2.0 / 1024.0;
            float2 ndc = float2(input.uv.x * 2.0 - 1.0, 1.0 - input.uv.y * 2.0);
            float3 rayDir = normalize(FaceForward.xyz + FaceRight.xyz * ndc.x + FaceUp.xyz * ndc.y);

            if (rayDir.z < -0.15) {
                return float4(0.05, 0.04, 0.08, 1.0);
            }

            float3 moonVec = normalize(float3(-0.82, 0.38, 0.24));

            // 1. Плавный фон (считается 1 раз)
            float h = saturate(rayDir.z);
            float3 colGround  = float3(0.086, 0.070, 0.133);
            float3 colHorizon = float3(0.11, 0.06, 0.16);
            float3 colMid     = float3(0.02, 0.03, 0.08);
            float3 colZenith  = float3(0.004, 0.006, 0.018);

            float3 sky = lerp(colGround, colHorizon, smoothstep(-0.08, 0.02, rayDir.z));
            sky = lerp(sky, colMid, smoothstep(0.02, 0.22, h));
            sky = lerp(sky, colZenith, smoothstep(0.16, 0.70, h));

            float moonDot = max(dot(rayDir, moonVec), 0.0);
            float duskGlow = pow(moonDot, 4.0) * exp(-abs(rayDir.z) * 6.5);
            sky += float3(0.12, 0.05, 0.10) * duskGlow;

            if (rayDir.z > 0.02) {
                sky += milkyWay(rayDir);
            }

            float halo = pow(moonDot, 18.0) * 0.12 + pow(moonDot, 130.0) * 0.32;
            sky += float3(0.35, 0.48, 0.75) * halo;

            // Кратеры читаем через tex2Dlod (работает без ошибок внутри ветвлений)
            float craters = tex2Dlod(NoiseMap, float4(rayDir.xy * 2.5, 0.0, 0.0)).r * 0.25;

            // 2. Сглаживание 4x для звёзд и края луны
            float2 o1 = ndc + float2(-0.375, -0.125) * texel;
            float2 o2 = ndc + float2( 0.125, -0.375) * texel;
            float2 o3 = ndc + float2(-0.125,  0.375) * texel;
            float2 o4 = ndc + float2( 0.375,  0.125) * texel;

            float3 d1 = normalize(FaceForward.xyz + FaceRight.xyz * o1.x + FaceUp.xyz * o1.y);
            float3 d2 = normalize(FaceForward.xyz + FaceRight.xyz * o2.x + FaceUp.xyz * o2.y);
            float3 d3 = normalize(FaceForward.xyz + FaceRight.xyz * o3.x + FaceUp.xyz * o3.y);
            float3 d4 = normalize(FaceForward.xyz + FaceRight.xyz * o4.x + FaceUp.xyz * o4.y);

            sky += (sampleSharpDetails(d1, moonVec, craters)
                  + sampleSharpDetails(d2, moonVec, craters)
                  + sampleSharpDetails(d3, moonVec, craters)
                  + sampleSharpDetails(d4, moonVec, craters)) * 0.25;

            return float4(saturate(sky * 0.5), 1.0);
        }


)";
    ID3DBlob *pBuf = nullptr;
    if (SUCCEEDED(D3DCompile(bakePsCode, std::strlen(bakePsCode), nullptr, nullptr, nullptr, "main", "ps_3_0", 0, 0, &pBuf, nullptr)) && pBuf)
    {
        device->CreatePixelShader(reinterpret_cast<const DWORD *>(pBuf->GetBufferPointer()), &pBakePS);
        pBuf->Release();
    }
    if (pBakePS)
    {
        IDirect3DSurface9 *pOldRT = nullptr;
        IDirect3DSurface9 *pOldDS = nullptr;
        device->GetRenderTarget(0, &pOldRT);
        device->GetDepthStencilSurface(&pOldDS);
        device->SetRenderTarget(0, pTempSurf);
        device->SetDepthStencilSurface(nullptr);
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetTexture(0, g_pNoiseTex);
        device->SetVertexShader(nullptr);
        device->SetPixelShader(pBakePS);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        struct BakeVert
        {
            float x, y, z, rhw, u, v;
        };
        float sz = static_cast<float>(CUBE_SIZE);
        std::array<BakeVert, 4> quad = {{{-0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f},
                                         {sz - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f},
                                         {-0.5f, sz - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f},
                                         {sz - 0.5f, sz - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f}}};
        // Базисы 6 граней D3DCUBEMAP_FACES: +X, -X, +Y, -Y, +Z, -Z
        struct FaceBasis
        {
            float rx, ry, rz, ux, uy, uz, fx, fy, fz;
        };
        static constexpr std::array<FaceBasis, 6> faces = {{
            {0, 0, -1, 0, 1, 0, 1, 0, 0}, // +X
            {0, 0, 1, 0, 1, 0, -1, 0, 0}, // -X
            {1, 0, 0, 0, 0, -1, 0, 1, 0}, // +Y
            {1, 0, 0, 0, 0, 1, 0, -1, 0}, // -Y
            {1, 0, 0, 0, 1, 0, 0, 0, 1},  // +Z
            {-1, 0, 0, 0, 1, 0, 0, 0, -1} // -Z
        }};
        for (int i = 0; i < 6; ++i)
        {
            std::array<float, 4> cR = {faces[i].rx, faces[i].ry, faces[i].rz, 0.0f};
            std::array<float, 4> cU = {faces[i].ux, faces[i].uy, faces[i].uz, 0.0f};
            std::array<float, 4> cF = {faces[i].fx, faces[i].fy, faces[i].fz, 0.0f};
            device->SetPixelShaderConstantF(0, cR.data(), 1);
            device->SetPixelShaderConstantF(1, cU.data(), 1);
            device->SetPixelShaderConstantF(2, cF.data(), 1);
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad.data(), sizeof(BakeVert));
            if (SUCCEEDED(device->GetRenderTargetData(pTempSurf, pSysMemSurf)))
            {
                IDirect3DSurface9 *pCubeFace = nullptr;
                if (SUCCEEDED(g_pSkyCube->GetCubeMapSurface(static_cast<D3DCUBEMAP_FACES>(i), 0, &pCubeFace)))
                {
                    D3DLOCKED_RECT srcRect, dstRect;
                    if (SUCCEEDED(pSysMemSurf->LockRect(&srcRect, nullptr, D3DLOCK_READONLY)))
                    {
                        if (SUCCEEDED(pCubeFace->LockRect(&dstRect, nullptr, 0)))
                        {
                            for (int y = 0; y < CUBE_SIZE; ++y)
                            {
                                std::memcpy(
                                    static_cast<uint8_t *>(dstRect.pBits) + y * dstRect.Pitch,
                                    static_cast<uint8_t *>(srcRect.pBits) + y * srcRect.Pitch,
                                    CUBE_SIZE * 4);
                            }
                            pCubeFace->UnlockRect();
                        }
                        pSysMemSurf->UnlockRect();
                    }
                    pCubeFace->Release();
                }
            }
        }
        device->SetRenderTarget(0, pOldRT);
        device->SetDepthStencilSurface(pOldDS);
        if (pOldRT)
            pOldRT->Release();
        if (pOldDS)
            pOldDS->Release();
        pBakePS->Release();
    }
    if (pTempSurf)
        pTempSurf->Release();
    if (pTempRT)
        pTempRT->Release();
    if (pSysMemSurf)
        pSysMemSurf->Release();
}
void InitResources(IDirect3DDevice9 *device)
{
    static bool s_bInitTried = false;
    if (s_bInitTried)
        return;
    s_bInitTried = true;
    CreateNoiseTexture(device);
    BakeStaticSkyCubemap(device);
    const char *vsCode = R"(
float4 CamRight  : register(c0);
float4 CamAt     : register(c1);
float4 CamUp     : register(c2);
float4 HalfPixel : register(c3);
struct VS_IN  { float2 pos : POSITION; };
struct VS_OUT { float4 pos : POSITION; float3 rayDir : TEXCOORD0; };
VS_OUT main(VS_IN input) {
VS_OUT output;
output.pos = float4(input.pos.x + HalfPixel.x, input.pos.y + HalfPixel.y, 0.9999, 1.0);
float2 ndc = float2(input.pos.x * CamRight.w, input.pos.y * CamAt.w);
output.rayDir = CamAt.xyz + CamRight.xyz * ndc.x + CamUp.xyz * ndc.y;
return output;
}
)";
    // Ультра-быстрый реалтайм-шейдер (~35 инструкций вместо 180): читает статику из SkyCube + рисует облака и сияние
    const char *psCode = R"(
sampler2D   NoiseMap : register(s0);
samplerCUBE SkyCube  : register(s1);
float4      TimeInfo : register(c0); // x = time (sec)
struct PS_IN { float3 rayDir : TEXCOORD0; };
// Быстрая полиномиальная аппроксимация exp(-x) (в 5 раз быстрее аппаратного exp)
float fastExpNeg(float x) {
return 1.0 / (1.0 + x + 0.48 * x * x);
}
float2 hash22(float2 p) {
float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
p3 += dot(p3, p3.yzx + 33.33);
return frac((p3.xx + p3.yz) * p3.zy);
}
float3 aurora(float3 dir, float time) {
if (dir.z <= 0.02) return float3(0.0, 0.0, 0.0);
float2 horiz = dir.xy * rsqrt(dot(dir.xy, dir.xy) + 0.0001);
float2 uv1 = horiz * 0.45 + float2(time * 0.004, -time * 0.003);
float2 uv2 = horiz * 0.90 - float2(time * 0.006,  time * 0.004);
float n1 = tex2D(NoiseMap, uv1).r;
float n2 = tex2D(NoiseMap, uv2).g;
float wave = sin(horiz.x * 5.0 - horiz.y * 4.0 + time * 0.3 + n1 * 6.5);
float ribbon = smoothstep(0.35, 0.95, wave) * smoothstep(0.35, 0.78, n2);
float rays = tex2D(NoiseMap, float2(horiz.x * 1.8 + n1 * 0.6 + time * 0.01, dir.z * 0.25)).r;
ribbon *= smoothstep(0.25, 0.85, rays);
float bandDist = (dir.z - 0.30 - (n1 - 0.5) * 0.08) * 9.0;
float band = fastExpNeg(bandDist * bandDist);
float vertFade = smoothstep(0.04, 0.18, dir.z) * smoothstep(0.75, 0.30, dir.z);
float hMix = saturate((dir.z - 0.16) * 3.5);
float3 auroraCol = lerp(float3(0.06, 0.65, 0.38), float3(0.35, 0.12, 0.68), hMix);
return auroraCol * (ribbon * band * vertFade * 0.55);
}
float3 shootingStar(float3 dir, float time) {
if (dir.z <= 0.08) return float3(0.0, 0.0, 0.0);
float cycle = floor(time * 0.22);
float t = frac(time * 0.22);
if (t > 0.25) return float3(0.0, 0.0, 0.0);
float2 skyUV = dir.xy / (dir.z + 0.5);
float prog = t * 4.0;
float2 rnd = hash22(float2(cycle, cycle * 3.17));
float2 startPos = (rnd - 0.5) * 1.6;
float angle = -0.55 - rnd.x * 0.5;
float2 vel = float2(cos(angle), sin(angle));
float2 head = startPos + vel * (prog * 1.1);
float2 toPixel = skyUV - head;
float along = dot(toPixel, -vel);
float perp = length(toPixel - (-vel) * along);
float tailLen = 0.22;
float tailMask = smoothstep(0.0, 0.02, along) * smoothstep(tailLen, 0.0, along);
float core = smoothstep(0.0045 * (1.0 - along / tailLen), 0.0, perp) * tailMask;
float headGlow = smoothstep(0.012, 0.0, length(toPixel));
return float3(0.85, 0.93, 1.0) * (core * 1.8 + headGlow * 1.4) * sin(prog * 3.14159);
}
float3 acesFilm(float3 x) {
return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}
float4 main(PS_IN input) : COLOR {
// Быстрая нормализация (rsqrt вместо полного normalize)
float3 rayDir = input.rayDir * rsqrt(dot(input.rayDir, input.rayDir));
if (rayDir.z < -0.15) {
return float4(0.05, 0.04, 0.08, 1.0);
}
// 1. Вся статика (градиент, звезды, Млечный Путь, луна) за 1 выборку из Cubemap!
float3 sky = texCUBE(SkyCube, rayDir).rgb * 2.0;
float time = TimeInfo.x;
// 2. Динамика (сияние + метеоры + облака)
if (rayDir.z > 0.005) {
sky += aurora(rayDir, time);
sky += shootingStar(rayDir, time);
float3 moonVec = float3(-0.82, 0.38, 0.24);
float moonDot = max(dot(rayDir, moonVec), 0.0);
float2 cloudUV = rayDir.xy / (rayDir.z + 0.16) * 0.18;
float2 wind = float2(time * 0.0008, time * 0.0003);
float n1 = tex2D(NoiseMap, cloudUV + wind).r;
float n2 = tex2D(NoiseMap, cloudUV * 2.1 - wind * 0.5 + n1 * 0.05).g;
float density = lerp(n1, n2, 0.45);
float densityLit = tex2D(NoiseMap, cloudUV + wind + float2(-0.007, 0.003)).r;
float edgeLight = saturate((density - densityLit) * 4.5 + 0.30);
float cloudMask = smoothstep(0.47, 0.75, density) * smoothstep(0.005, 0.18, rayDir.z);
float3 cloudShadow = float3(0.008, 0.010, 0.025);
float moonPow = moonDot * moonDot;
float3 cloudSilver = float3(0.18, 0.24, 0.38) * (0.35 + moonPow * moonPow * 1.1);
sky = lerp(sky, lerp(cloudShadow, cloudSilver, edgeLight), cloudMask * 0.90);
}
return float4(acesFilm(sky * 0.72), 1.0);
}
)";
    ID3DBlob *pBuf = nullptr;
    ID3DBlob *pErr = nullptr;
    if (SUCCEEDED(D3DCompile(vsCode, std::strlen(vsCode), nullptr, nullptr, nullptr, "main", "vs_3_0", 0, 0, &pBuf, &pErr)) && pBuf)
    {
        device->CreateVertexShader(reinterpret_cast<const DWORD *>(pBuf->GetBufferPointer()), &g_pSkyVS);
        pBuf->Release();
    }
    if (pErr)
    {
        pErr->Release();
        pErr = nullptr;
    }
    if (SUCCEEDED(D3DCompile(psCode, std::strlen(psCode), nullptr, nullptr, nullptr, "main", "ps_3_0", 0, 0, &pBuf, &pErr)) && pBuf)
    {
        device->CreatePixelShader(reinterpret_cast<const DWORD *>(pBuf->GetBufferPointer()), &g_pSkyPS);
        pBuf->Release();
    }
    if (pErr)
        pErr->Release();
}
void __cdecl hkTimeCycleUpdate()
{
    oTimeCycleUpdate();
    *reinterpret_cast<uint8_t*>(0xB70153) = 23;
    *reinterpret_cast<uint8_t*>(0xB70152) = 0;
    CurrentColours.m_nSkyBottomRed = 22;
    CurrentColours.m_nSkyBottomGreen = 18;
    CurrentColours.m_nSkyBottomBlue = 34;
    CurrentColours.m_nSkyTopRed = 4;
    CurrentColours.m_nSkyTopGreen = 6;
    CurrentColours.m_nSkyTopBlue = 14;
    CurrentColours.m_fDirectionalRed = 0.24f;
    CurrentColours.m_fDirectionalGreen = 0.22f;
    CurrentColours.m_fDirectionalBlue = 0.34f;
    CurrentColours.m_fAmbientRed = 0.11f;
    CurrentColours.m_fAmbientGreen = 0.11f;
    CurrentColours.m_fAmbientBlue = 0.17f;
    CurrentColours.m_fAmbientRed_Obj = 0.12f;
    CurrentColours.m_fAmbientGreen_Obj = 0.12f;
    CurrentColours.m_fAmbientBlue_Obj = 0.18f;
}
void __cdecl hkCloudsRender()
{
    uintptr_t devPtr = *reinterpret_cast<uintptr_t*>(ADDR_D3D9_DEVICE);
    IDirect3DDevice9 *device = reinterpret_cast<IDirect3DDevice9 *>(devPtr);
    if (!device)
        return;
    InitResources(device);
    if (!g_pSkyVS || !g_pSkyPS || !g_pNoiseTex || !g_pSkyCube)
    {
        oCloudsRender();
        return;
    }
    RwMatrix *camMat = GetActiveRwCameraMatrix();
    if (!camMat)
    {
        oCloudsRender();
        return;
    }
    D3DVIEWPORT9 vp;
    device->GetViewport(&vp);
    float aspect = (vp.Height > 0) ? ((float)vp.Width / (float)vp.Height) : (16.0f / 9.0f);
    float invW = (vp.Width > 0) ? (1.0f / (float)vp.Width) : 0.0f;
    float invH = (vp.Height > 0) ? (1.0f / (float)vp.Height) : 0.0f;
    float fovDeg = (CameraFOV > 10.0f && CameraFOV < 170.0f) ? CameraFOV : 70.0f;
    float tanHalfHorizFov = std::tan((fovDeg * 0.5f) * (3.14159265f / 180.0f));
    float tanHalfVertFov = tanHalfHorizFov / aspect;
    float timeSec = (float)TimeInMs * 0.001f;
    std::array<float, 4> vsRight = {-camMat->right.x, -camMat->right.y, -camMat->right.z, tanHalfHorizFov};
    std::array<float, 4> vsAt = {camMat->at.x, camMat->at.y, camMat->at.z, tanHalfVertFov};
    std::array<float, 4> vsUp = {camMat->up.x, camMat->up.y, camMat->up.z, 0.0f};
    std::array<float, 4> vsHalf = {-invW, invH, 0.0f, 0.0f};
    device->SetVertexShaderConstantF(0, vsRight.data(), 1);
    device->SetVertexShaderConstantF(1, vsAt.data(), 1);
    device->SetVertexShaderConstantF(2, vsUp.data(), 1);
    device->SetVertexShaderConstantF(3, vsHalf.data(), 1);
    std::array<float, 4> psTime = {timeSec, 0.0f, 0.0f, 0.0f};
    device->SetPixelShaderConstantF(0, psTime.data(), 1);
    
    DWORD prevZEnable = TRUE, prevZWrite = TRUE, prevAlphaBlend = FALSE, prevCull = D3DCULL_CCW;
    device->GetRenderState(D3DRS_ZENABLE, &prevZEnable);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &prevZWrite);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &prevAlphaBlend);
    device->GetRenderState(D3DRS_CULLMODE, &prevCull);

    device->SetRenderState(D3DRS_ZENABLE, TRUE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

    device->SetTexture(0, g_pNoiseTex);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

    device->SetTexture(1, g_pSkyCube);
    device->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

    static constexpr std::array<SkyVertex3D, 4> quad3D = {{
        { -1.0f,  1.0f, 0.0f },
        {  1.0f,  1.0f, 0.0f },
        { -1.0f, -1.0f, 0.0f },
        {  1.0f, -1.0f, 0.0f }
    }};

    device->SetFVF(D3DFVF_XYZ);
    device->SetVertexShader(g_pSkyVS);
    device->SetPixelShader(g_pSkyPS);
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad3D.data(), sizeof(SkyVertex3D));

    // Прямой сброс без GetRenderState (ALPHABLENDENABLE = TRUE для CWaterLevel::RenderWater)
    device->SetTexture(0, nullptr);
    device->SetTexture(1, nullptr);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetRenderState(D3DRS_ZENABLE, prevZEnable);
    device->SetRenderState(D3DRS_ZWRITEENABLE, prevZWrite);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, prevAlphaBlend);
    device->SetRenderState(D3DRS_CULLMODE, prevCull);
}

DWORD WINAPI InitThread(LPVOID)
{
    while (*reinterpret_cast<uintptr_t*>(ADDR_D3D9_DEVICE) == 0)
    {
        Sleep(100);
    }
    if (MH_Initialize() == MH_OK)
    {
        MH_CreateHook(reinterpret_cast<void *>(ADDR_TIMECYCLE_UPDATE), reinterpret_cast<void *>(&hkTimeCycleUpdate), reinterpret_cast<void **>(&oTimeCycleUpdate));
        MH_CreateHook(reinterpret_cast<void *>(ADDR_CLOUDS_RENDER), reinterpret_cast<void *>(&hkCloudsRender), reinterpret_cast<void **>(&oCloudsRender));
        MH_EnableHook(MH_ALL_HOOKS);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        // Освобождаем ресурсы вручную только при штатной выгрузке DLL (FreeLibrary).
        // При закрытии игры (lpReserved != nullptr) Windows и драйвер очистят VRAM сами без риска зависания.
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        if (g_pSkyCube)  g_pSkyCube->Release();
        if (g_pNoiseTex) g_pNoiseTex->Release();
        if (g_pSkyPS)    g_pSkyPS->Release();
        if (g_pSkyVS)    g_pSkyVS->Release();
    }
    return TRUE;
}
