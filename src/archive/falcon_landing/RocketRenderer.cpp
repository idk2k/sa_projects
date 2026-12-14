#define NOMINMAX
#include "RocketRenderer.h"
#include "GtaEngine.h"
#include <d3d9.h>
#include <vector>
#include <cmath>
#include <algorithm>
#include <array>
#include <random>

struct D3DVertex
{
    float x, y, z;
    DWORD color;
};
#define D3DFVF_ROCKET (D3DFVF_XYZ | D3DFVF_DIFFUSE)

static LPDIRECT3DDEVICE9 GetD3DDevice()
{
    return *(LPDIRECT3DDEVICE9 *)0xC97C28;
}

struct SavedStates
{
    DWORD lighting, cullMode, zEnable, zFunc, zWrite, fogEnable, alphaTest, alphaBlend, srcBlend, destBlend, fvf;
    DWORD colorOp, colorArg1, alphaOp, alphaArg1;
    IDirect3DBaseTexture9 *tex0 = nullptr;
    IDirect3DVertexShader9 *vs = nullptr;
    IDirect3DPixelShader9 *ps = nullptr;
};

struct FastD3DState
{
    DWORD lighting, fogEnable, cullMode, zEnable, zFunc, zWrite;
    DWORD alphaTest, alphaBlend, srcBlend, destBlend;
    DWORD colorVertex, diffuseMatSrc, shadeMode, fvf;
    DWORD colorOp, colorArg1, colorArg2, alphaOp, alphaArg1, alphaArg2;
    IDirect3DBaseTexture9 *tex0 = nullptr;
    IDirect3DVertexShader9 *vs = nullptr;
    IDirect3DPixelShader9 *ps = nullptr;
    IDirect3DVertexBuffer9 *vb0 = nullptr;
    UINT vbOffset = 0, vbStride = 0;
    IDirect3DIndexBuffer9 *ib = nullptr;
};

static FastD3DState g_SavedD3D;

static bool BeginOriginalRender(LPDIRECT3DDEVICE9 dev, bool additiveAlpha, bool alphaBlend = false)
{
    if (!dev || dev->TestCooperativeLevel() != D3D_OK)
        return false;

    // 1. Сохраняем все регистры, влияющие на геометрию и шрифты HUD (без CreateStateBlock!)
    dev->GetRenderState(D3DRS_LIGHTING, &g_SavedD3D.lighting);
    dev->GetRenderState(D3DRS_FOGENABLE, &g_SavedD3D.fogEnable);
    dev->GetRenderState(D3DRS_CULLMODE, &g_SavedD3D.cullMode);
    dev->GetRenderState(D3DRS_ZENABLE, &g_SavedD3D.zEnable);
    dev->GetRenderState(D3DRS_ZFUNC, &g_SavedD3D.zFunc);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &g_SavedD3D.zWrite);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &g_SavedD3D.alphaTest);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &g_SavedD3D.alphaBlend);
    dev->GetRenderState(D3DRS_SRCBLEND, &g_SavedD3D.srcBlend);
    dev->GetRenderState(D3DRS_DESTBLEND, &g_SavedD3D.destBlend);
    dev->GetRenderState(D3DRS_COLORVERTEX, &g_SavedD3D.colorVertex);
    dev->GetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, &g_SavedD3D.diffuseMatSrc);
    dev->GetRenderState(D3DRS_SHADEMODE, &g_SavedD3D.shadeMode);

    dev->GetTextureStageState(0, D3DTSS_COLOROP, &g_SavedD3D.colorOp);
    dev->GetTextureStageState(0, D3DTSS_COLORARG1, &g_SavedD3D.colorArg1);
    dev->GetTextureStageState(0, D3DTSS_COLORARG2, &g_SavedD3D.colorArg2);
    dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &g_SavedD3D.alphaOp);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG1, &g_SavedD3D.alphaArg1);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG2, &g_SavedD3D.alphaArg2);

    dev->GetFVF(&g_SavedD3D.fvf);
    dev->GetTexture(0, &g_SavedD3D.tex0);
    dev->GetVertexShader(&g_SavedD3D.vs);
    dev->GetPixelShader(&g_SavedD3D.ps);

    // 2. Устанавливаем быстрое состояние для 3D-геометрии ракеты
    dev->GetStreamSource(0, &g_SavedD3D.vb0, &g_SavedD3D.vbOffset, &g_SavedD3D.vbStride);
    dev->GetIndices(&g_SavedD3D.ib);

    dev->SetTexture(0, nullptr);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetFVF(D3DFVF_ROCKET);

    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORVERTEX, TRUE);
    dev->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1);
    dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);

    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);

    if (additiveAlpha)
    {
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    }
    else if (alphaBlend)
    {
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    }
    else
    {
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    }
    return true;
}

static void EndOriginalRender()
{
    LPDIRECT3DDEVICE9 dev = GetD3DDevice();
    if (!dev)
        return;

    dev->SetRenderState(D3DRS_LIGHTING, g_SavedD3D.lighting);
    dev->SetRenderState(D3DRS_FOGENABLE, g_SavedD3D.fogEnable);
    dev->SetRenderState(D3DRS_CULLMODE, g_SavedD3D.cullMode);
    dev->SetRenderState(D3DRS_ZENABLE, g_SavedD3D.zEnable);
    dev->SetRenderState(D3DRS_ZFUNC, g_SavedD3D.zFunc);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, g_SavedD3D.zWrite);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, g_SavedD3D.alphaTest);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, g_SavedD3D.alphaBlend);
    dev->SetRenderState(D3DRS_SRCBLEND, g_SavedD3D.srcBlend);
    dev->SetRenderState(D3DRS_DESTBLEND, g_SavedD3D.destBlend);
    dev->SetRenderState(D3DRS_COLORVERTEX, g_SavedD3D.colorVertex);
    dev->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, g_SavedD3D.diffuseMatSrc);
    dev->SetRenderState(D3DRS_SHADEMODE, g_SavedD3D.shadeMode);

    dev->SetTextureStageState(0, D3DTSS_COLOROP, g_SavedD3D.colorOp);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, g_SavedD3D.colorArg1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, g_SavedD3D.colorArg2);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, g_SavedD3D.alphaOp);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, g_SavedD3D.alphaArg1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, g_SavedD3D.alphaArg2);

    dev->SetFVF(g_SavedD3D.fvf);
    dev->SetTexture(0, g_SavedD3D.tex0);
    dev->SetVertexShader(g_SavedD3D.vs);
    dev->SetPixelShader(g_SavedD3D.ps);

    dev->SetStreamSource(0, g_SavedD3D.vb0, g_SavedD3D.vbOffset, g_SavedD3D.vbStride);
    dev->SetIndices(g_SavedD3D.ib);

    if (g_SavedD3D.vb0)
    {
        g_SavedD3D.vb0->Release();
        g_SavedD3D.vb0 = nullptr;
    }
    if (g_SavedD3D.ib)
    {
        g_SavedD3D.ib->Release();
        g_SavedD3D.ib = nullptr;
    }

    if (g_SavedD3D.tex0)
    {
        g_SavedD3D.tex0->Release();
        g_SavedD3D.tex0 = nullptr;
    }
    if (g_SavedD3D.vs)
    {
        g_SavedD3D.vs->Release();
        g_SavedD3D.vs = nullptr;
    }
    if (g_SavedD3D.ps)
    {
        g_SavedD3D.ps->Release();
        g_SavedD3D.ps = nullptr;
    }
}

static void PushQuad(std::vector<D3DVertex> &verts, const Vec3 &p0, const Vec3 &p1, const Vec3 &p2, const Vec3 &p3, DWORD c0, DWORD c1)
{
    verts.push_back({p0.x, p0.y, p0.z, c0});
    verts.push_back({p1.x, p1.y, p1.z, c0});
    verts.push_back({p2.x, p2.y, p2.z, c1});

    verts.push_back({p0.x, p0.y, p0.z, c0});
    verts.push_back({p2.x, p2.y, p2.z, c1});
    verts.push_back({p3.x, p3.y, p3.z, c1});
}

static DWORD ShadeColor(DWORD col, float factor)
{
    uint8_t a = (col >> 24) & 0xFF;
    uint8_t r = (uint8_t)std::clamp(((col >> 16) & 0xFF) * factor, 0.0f, 255.0f);
    uint8_t g = (uint8_t)std::clamp(((col >> 8) & 0xFF) * factor, 0.0f, 255.0f);
    uint8_t b = (uint8_t)std::clamp((col & 0xFF) * factor, 0.0f, 255.0f);
    return D3DCOLOR_ARGB(a, r, g, b);
}

static void PushCylinder(std::vector<D3DVertex> &verts, const Vec3 &pBot, const Vec3 &pTop, float rBot, float rTop, int segs, DWORD cBot, DWORD cTop)
{
    Vec3 axis = pTop - pBot;
    float len = axis.Length();
    if (len < 1e-4f)
        return;
    Vec3 up = axis / len;

    Vec3 ref = (std::fabs(up.z) < 0.9f) ? Vec3(0, 0, 1) : Vec3(1, 0, 0);
    Vec3 right = Cross(up, ref).Normalized();
    Vec3 fwd = Cross(right, up).Normalized();

    Vec3 sunDir = Vec3(0.6f, 0.5f, 0.6f).Normalized();

    const float twoPi = 6.2831853f;
    for (int i = 0; i < segs; ++i)
    {
        float a0 = (twoPi * i) / segs;
        float a1 = (twoPi * (i + 1)) / segs;

        Vec3 dir0 = right * std::cos(a0) + fwd * std::sin(a0);
        Vec3 dir1 = right * std::cos(a1) + fwd * std::sin(a1);
        Vec3 normal = (dir0 + dir1).Normalized();

        // Мягкая светотень от солнца (0.68 в тени .. 1.00 на свету)
        float shade = 0.84f + 0.16f * Dot(normal, sunDir);
        DWORD scBot = ShadeColor(cBot, shade);
        DWORD scTop = ShadeColor(cTop, shade);

        PushQuad(verts, pBot + dir0 * rBot, pBot + dir1 * rBot, pTop + dir1 * rTop, pTop + dir0 * rTop, scBot, scTop);
    }
}

static void PushBox(std::vector<D3DVertex> &verts, const Vec3 &center, const Vec3 &ax, const Vec3 &ay, const Vec3 &az, float hx, float hy, float hz, DWORD color)
{
    Vec3 v0 = center - ax * hx - ay * hy - az * hz;
    Vec3 v1 = center + ax * hx - ay * hy - az * hz;
    Vec3 v2 = center + ax * hx + ay * hy - az * hz;
    Vec3 v3 = center - ax * hx + ay * hy - az * hz;
    Vec3 v4 = center - ax * hx - ay * hy + az * hz;
    Vec3 v5 = center + ax * hx - ay * hy + az * hz;
    Vec3 v6 = center + ax * hx + ay * hy + az * hz;
    Vec3 v7 = center - ax * hx + ay * hy + az * hz;

    PushQuad(verts, v0, v1, v2, v3, color, color);
    PushQuad(verts, v4, v5, v6, v7, color, color);
    PushQuad(verts, v0, v1, v5, v4, color, color);
    PushQuad(verts, v2, v3, v7, v6, color, color);
    PushQuad(verts, v1, v2, v6, v5, color, color);
    PushQuad(verts, v3, v0, v4, v7, color, color);
}

// --- ПЫЛЬ И ДЫМ ПРИ ПОСАДКЕ ---
struct SmokeParticle
{
    Vec3 pos;
    Vec3 vel;
    float radius;
    float growRate;
    float life;
    float maxLife;
    uint8_t baseGray;
};

static std::vector<SmokeParticle> g_SmokeParticles;
static DWORD g_LastSmokeTick = 0;

static void SpawnLandingDust(const Vec3 &groundHitPos, const Vec3 &exhaustDir, float throttle, float plumeDist)
{
    if (throttle < 0.08f || plumeDist < 0.0f || plumeDist > 26.0f || g_SmokeParticles.size() > 280)
        return;

    static std::mt19937 rng(42);
    std::uniform_real_distribution<float> angleDist(0.0f, 6.2831853f);
    std::uniform_real_distribution<float> speedDist(6.0f, 15.0f);
    std::uniform_real_distribution<float> lifeDist(0.75f, 1.45f);
    std::uniform_int_distribution<int> grayDist(195, 235);

    float intensity = (1.0f - plumeDist / 26.0f) * throttle;
    int count = std::max(1, (int)(intensity * 4.5f));

    // Горизонтальный снос струи: если ракета наклонена, газы сдувают пыль в сторону наклона струи
    Vec3 blowBias(exhaustDir.x * 9.0f, exhaustDir.y * 9.0f, 0.0f);

    for (int i = 0; i < count; ++i)
    {
        float ang = angleDist(rng);
        float spd = speedDist(rng) * (0.5f + intensity * 0.7f);

        SmokeParticle sp;
        sp.pos = Vec3(
            groundHitPos.x + std::cos(ang) * 1.1f,
            groundHitPos.y + std::sin(ang) * 1.1f,
            groundHitPos.z + 0.25f);
        sp.vel = Vec3(
            std::cos(ang) * spd + blowBias.x,
            std::sin(ang) * spd + blowBias.y,
            0.5f + intensity * 1.2f);
        sp.radius = 0.9f + intensity * 0.85f;
        sp.growRate = 2.4f + intensity * 2.0f;
        sp.life = 0.0f;
        sp.maxLife = lifeDist(rng);
        sp.baseGray = (uint8_t)grayDist(rng);
        g_SmokeParticles.push_back(sp);
    }
}

static void UpdateAndRenderSmoke(LPDIRECT3DDEVICE9 dev)
{
    DWORD now = GetTickCount();
    float dt = (g_LastSmokeTick == 0) ? 0.016f : std::clamp((now - g_LastSmokeTick) * 0.001f, 0.001f, 0.05f);
    g_LastSmokeTick = now;

    if (g_SmokeParticles.empty())
        return;

    static std::vector<D3DVertex> smokeTris;
    smokeTris.clear();

    Vec3 camPos = GtaEngine::GetCameraPosition();

    for (size_t i = 0; i < g_SmokeParticles.size();)
    {
        SmokeParticle &p = g_SmokeParticles[i];
        p.life += dt;
        if (p.life >= p.maxLife)
        {
            g_SmokeParticles[i] = g_SmokeParticles.back();
            g_SmokeParticles.pop_back();
            continue;
        }

        p.pos += p.vel * dt;
        p.vel.x *= (1.0f - 2.0f * dt);
        p.vel.y *= (1.0f - 2.0f * dt);
        p.vel.z += 1.1f * dt;
        p.radius += p.growRate * dt;

        float t = p.life / p.maxLife;
        uint8_t alpha = (uint8_t)std::clamp((1.0f - t) * (1.0f - t) * 95.0f, 0.0f, 255.0f);

        Vec3 toCam = (camPos - p.pos).Normalized();
        if (toCam.LengthSq() < 0.01f)
            toCam = Vec3(0, 1, 0);
        Vec3 right = Cross(toCam, Vec3(0, 0, 1)).Normalized();
        Vec3 up = Cross(right, toCam).Normalized();

        static const std::array<float, 6> kCos6 = {1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f};
        static const std::array<float, 6> kSin6 = {0.0f, 0.866025f, 0.866025f, 0.0f, -0.866025f, -0.866025f};

        DWORD centerCol = D3DCOLOR_ARGB(alpha, p.baseGray, p.baseGray, p.baseGray);
        DWORD edgeCol = D3DCOLOR_ARGB(0, p.baseGray, p.baseGray, p.baseGray);

        for (int s = 0; s < 6; ++s)
        {
            int next = (s + 1) % 6;
            Vec3 v0 = p.pos + (right * kCos6.at(s) + up * kSin6.at(s)) * p.radius;
            Vec3 v1 = p.pos + (right * kCos6.at(next) + up * kSin6.at(next)) * p.radius;

            smokeTris.push_back({p.pos.x, p.pos.y, p.pos.z, centerCol});
            smokeTris.push_back({v0.x, v0.y, v0.z, edgeCol});
            smokeTris.push_back({v1.x, v1.y, v1.z, edgeCol});
        }

        ++i;
    }

    SavedStates st;
    if (!smokeTris.empty() && BeginOriginalRender(dev, false, true))
    {
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(smokeTris.size() / 3), smokeTris.data(), sizeof(D3DVertex));
        EndOriginalRender();
    }
}
namespace RocketRenderer
{
    void Render(const RocketPhysics &rocket, const RocketControls &controls)
    {
        if (rocket.state == RocketState::Inactive)
            return;
        LPDIRECT3DDEVICE9 dev = GetD3DDevice();
        if (!dev)
            return;
        Vec3 ax = rocket.orient.Rotate(Vec3(1, 0, 0));
        Vec3 ay = rocket.orient.Rotate(Vec3(0, 1, 0));
        Vec3 az = rocket.orient.Rotate(Vec3(0, 0, 1));
        auto ToWorld = [&](const Vec3 &local) -> Vec3
        {
            return rocket.pos + ax * local.x + ay * local.y + az * local.z;
        };
        static std::vector<D3DVertex> solidTris;
        solidTris.clear();
        const float R = rocket.radius;
        const float H = rocket.height;
        const float zBot = -H * 0.5f;
        const float zTop = H * 0.5f;
        DWORD colWhite = D3DCOLOR_ARGB(255, 180, 185, 192);
        DWORD colSoot = D3DCOLOR_ARGB(255, 118, 122, 130);
        DWORD colBlack = D3DCOLOR_ARGB(255, 22, 24, 28);
        DWORD colDark = D3DCOLOR_ARGB(255, 42, 46, 52);
        DWORD colNozzle = D3DCOLOR_ARGB(255, 30, 30, 35);
        DWORD colStripe = D3DCOLOR_ARGB(255, 18, 75, 155);

        // 1. Основной корпус Falcon 9
        PushCylinder(solidTris, ToWorld(Vec3(0, 0, zBot + 0.5f)), ToWorld(Vec3(0, 0, zBot + H * 0.35f)), R, R, 16, colSoot, colWhite);
        PushCylinder(solidTris, ToWorld(Vec3(0, 0, zBot + H * 0.35f)), ToWorld(Vec3(0, 0, zTop - 1.8f)), R, R, 16, colWhite, colWhite);
        // Синяя полоса SpaceX
        PushCylinder(solidTris, ToWorld(Vec3(0, 0, zBot + H * 0.52f)), ToWorld(Vec3(0, 0, zBot + H * 0.58f)), R * 1.01f, R * 1.01f, 16, colStripe, colStripe);
        // 2. Чёрная межступенчатая секция (Interstage)
        PushCylinder(solidTris, ToWorld(Vec3(0, 0, zTop - 1.8f)), ToWorld(Vec3(0, 0, zTop - 0.15f)), R * 1.02f, R * 1.02f, 16, colBlack, colBlack);
        PushCylinder(solidTris, ToWorld(Vec3(0, 0, zTop - 0.15f)), ToWorld(Vec3(0, 0, zTop + 0.25f)), R * 1.02f, R * 0.45f, 16, colBlack, colDark);
        // 3. 4 титановых решетчатых руля (Grid Fins)
        float finZ = zTop - 1.35f;
        for (int i = 0; i < 4; ++i)
        {
            float a = i * 1.5707963f;
            Vec3 dir(std::cos(a), std::sin(a), 0.0f);
            Vec3 perp(-std::sin(a), std::cos(a), 0.0f);
            Vec3 finCenter = ToWorld(dir * (R + 0.42f) + Vec3(0, 0, finZ));
            Vec3 fAx = rocket.orient.Rotate(dir);
            Vec3 fAy = rocket.orient.Rotate(perp);
            PushBox(solidTris, finCenter, fAx, fAy, az, 0.42f, 0.32f, 0.05f, colDark);
        }
        // 4. Сопло двигателя Merlin 1D
        Vec3 nozzleBase = ToWorld(Vec3(0, 0, zBot + 0.5f));
        Vec3 nozzleTip = ToWorld(Vec3(0, 0, zBot - 0.55f));
        PushCylinder(solidTris, nozzleTip, nozzleBase, R * 0.52f, R * 0.28f, 14, colNozzle, colBlack);
        // 5. 4 посадочные опоры (Landing Legs — сложены вдоль корпуса вверх, раскрываются вниз как у Falcon 9)
        float rawDeploy = std::clamp((48.0f - rocket.altitudeAGL) / 30.0f, 0.0f, 1.0f);
        if (rocket.state == RocketState::Landed)
            rawDeploy = 1.0f;

        // Плавная кинематика раскрытия (smoothstep)
        float deploy = rawDeploy * rawDeploy * (3.0f - 2.0f * rawDeploy);

        // 0.03 рад (~1.7 град) в сложенном виде (прижаты вдоль корпуса ВВЕРХ) -> 2.12 рад (~121.5 град) в раскрытом виде ВНИЗ
        float legAngle = 0.03f + deploy * 2.09f;
        float legLength = 3.75f;

        for (int i = 0; i < 4; ++i)
        {
            float a = i * 1.5707963f + 0.785398f;
            Vec3 radDir(std::cos(a), std::sin(a), 0.0f);

            // Нижний шарнир у основания двигателя
            Vec3 hingeLocal = radDir * (R * 1.02f) + Vec3(0, 0, zBot + 0.35f);

            // При legAngle = 0.03 опора направлена ВВЕРХ (+cos) вдоль бака; при 2.12 — ВНИЗ (-cos) и наружу (+sin)
            Vec3 footLocal = hingeLocal + radDir * (std::sin(legAngle) * legLength) + Vec3(0, 0, std::cos(legAngle) * legLength);

            Vec3 hingeW = ToWorld(hingeLocal);
            Vec3 footW = ToWorld(footLocal);

            // Основной силовой обтекатель опоры (конический профиль, как у Falcon 9)
            PushCylinder(solidTris, footW, hingeW, 0.07f, 0.19f, 8, colBlack, colDark);

            // Внутренний телескопический поршень (появляется при раскрытии опоры)
            if (deploy > 0.25f)
            {
                float strutFade = std::clamp((deploy - 0.25f) / 0.75f, 0.0f, 1.0f);
                Vec3 strutUpperW = ToWorld(radDir * (R * 0.96f) + Vec3(0, 0, zBot + 0.45f + strutFade * 2.1f));
                Vec3 legMidW = hingeW * 0.42f + footW * 0.58f;
                PushCylinder(solidTris, legMidW, strutUpperW, 0.045f, 0.055f, 6, colSoot, colDark);
            }
        }

        SavedStates stSolid;
        if (BeginOriginalRender(dev, false, false))
        {
            if (!solidTris.empty())
            {
                dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(solidTris.size() / 3), solidTris.data(), sizeof(D3DVertex));
            }
            EndOriginalRender();
        }
        // 6. Реактивный факел + свет + пыль
        if (rocket.throttle > 0.02f && rocket.fuelMass > 0.0f && rocket.state == RocketState::Flying)
        {
            static std::vector<D3DVertex> flameTris;
            flameTris.clear();
            float pulse = 0.92f + 0.08f * std::sin((float)GetTickCount() * 0.045f);
            float flameLen = (2.8f + rocket.throttle * 7.8f) * pulse;
            float flameRad = R * (0.48f + rocket.throttle * 0.35f);

            Vec3 wStart = nozzleTip;
            Vec3 wMid = ToWorld(Vec3(controls.yaw * 0.5f, -controls.pitch * 0.5f, zBot - 0.55f - flameLen * 0.35f));
            Vec3 wEnd = ToWorld(Vec3(controls.yaw * 1.4f, -controls.pitch * 1.4f, zBot - 0.55f - flameLen));

            DWORD cCoreWhite = D3DCOLOR_ARGB(240, 255, 255, 235);
            DWORD cCoreYellow = D3DCOLOR_ARGB(200, 255, 200, 70);
            DWORD cOuterOrg = D3DCOLOR_ARGB(140, 255, 110, 20);
            DWORD cTipFade = D3DCOLOR_ARGB(0, 255, 60, 10);
            PushCylinder(flameTris, wMid, wStart, flameRad * 0.55f, flameRad * 0.45f, 12, cCoreYellow, cCoreWhite);
            PushCylinder(flameTris, wEnd, wStart, 0.05f, flameRad, 12, cTipFade, cOuterOrg);
            SavedStates stFlame;
            if (BeginOriginalRender(dev, true, false))
            {
                dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(flameTris.size() / 3), flameTris.data(), sizeof(D3DVertex));
                EndOriginalRender();
            }
            // Вычисляем точку пересечения луча струи двигателя с землёй (с учётом наклона ракеты и угла сопла)
            Vec3 exhaustDir = (wEnd - wStart).Normalized();
            if (exhaustDir.z < -0.15f)
            {
                float tHit = (rocket.groundZ - wStart.z) / exhaustDir.z;
                if (tHit > 0.0f && tHit < 26.0f)
                {
                    Vec3 groundImpact = wStart + exhaustDir * tHit;
                    SpawnLandingDust(groundImpact, exhaustDir, rocket.throttle, tHit);
                }
            }
        }
        // UpdateAndRenderSmoke(dev);
    }

    void RenderLandingPad(const Vec3 &center, float groundZ, float padRadius)
    {
        LPDIRECT3DDEVICE9 dev = GetD3DDevice();
        if (!dev)
            return;
        static std::vector<D3DVertex> tris;
        tris.clear();
        const int segs = 36;
        const float twoPi = 6.2831853f;
        float z = groundZ + 0.08f;
        DWORD colAsphalt = D3DCOLOR_ARGB(230, 32, 36, 42);
        DWORD colRing = D3DCOLOR_ARGB(250, 235, 240, 245);
        DWORD colX = D3DCOLOR_ARGB(240, 0, 195, 255);
        for (int i = 0; i < segs; ++i)
        {
            float a0 = (twoPi * i) / segs;
            float a1 = (twoPi * (i + 1)) / segs;
            Vec3 c(center.x, center.y, z);
            Vec3 p0(center.x + std::cos(a0) * padRadius, center.y + std::sin(a0) * padRadius, z);
            Vec3 p1(center.x + std::cos(a1) * padRadius, center.y + std::sin(a1) * padRadius, z);
            tris.push_back({c.x, c.y, c.z, colAsphalt});
            tris.push_back({p0.x, p0.y, p0.z, colAsphalt});
            tris.push_back({p1.x, p1.y, p1.z, colAsphalt});
            float rIn = padRadius * 0.88f;
            Vec3 ri0(center.x + std::cos(a0) * rIn, center.y + std::sin(a0) * rIn, z + 0.02f);
            Vec3 ri1(center.x + std::cos(a1) * rIn, center.y + std::sin(a1) * rIn, z + 0.02f);
            Vec3 ro0(p0.x, p0.y, z + 0.02f);
            Vec3 ro1(p1.x, p1.y, z + 0.02f);
            PushQuad(tris, ri0, ro0, ro1, ri1, colRing, colRing);
        }
        float arm = padRadius * 0.55f;
        float w = 0.65f;
        float zx = z + 0.03f;
        PushQuad(tris, Vec3(center.x - arm, center.y - w, zx), Vec3(center.x + arm, center.y - w, zx), Vec3(center.x + arm, center.y + w, zx), Vec3(center.x - arm, center.y + w, zx), colX, colX);
        PushQuad(tris, Vec3(center.x - w, center.y - arm, zx), Vec3(center.x + w, center.y - arm, zx), Vec3(center.x + w, center.y + arm, zx), Vec3(center.x - w, center.y + arm, zx), colX, colX);
        SavedStates st;
        if (BeginOriginalRender(dev, false, true))
        {
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(tris.size() / 3), tris.data(), sizeof(D3DVertex));
            EndOriginalRender();
            UpdateAndRenderSmoke(dev);
        }
    }
    void RenderTrajectory(const RocketPhysics &rocket, const Vec3 &padCenter, float groundZ)
    {
        if (rocket.state != RocketState::Flying)
            return;
        LPDIRECT3DDEVICE9 dev = GetD3DDevice();
        if (!dev)
            return;
        static std::vector<Vec3> pts;
        pts.clear();
        Vec3 p = rocket.pos;
        Vec3 v = rocket.vel;
        float dt = 0.15f;
        for (int i = 0; i < 60; ++i)
        {
            pts.push_back(p);
            v.z -= rocket.gravity * dt;
            p += v * dt;
            if (p.z <= groundZ)
            {
                p.z = groundZ;
                pts.push_back(p);
                break;
            }
        }
        if (pts.size() < 2)
            return;
        static std::vector<D3DVertex> lineVerts;
        lineVerts.clear();
        for (size_t i = 0; i + 1 < pts.size(); ++i)
        {
            DWORD c = D3DCOLOR_ARGB(170, 0, 220, 255);
            lineVerts.push_back({pts[i].x, pts[i].y, pts[i].z, c});
            lineVerts.push_back({pts[i + 1].x, pts[i + 1].y, pts[i + 1].z, c});
        }
        SavedStates st;
        if (BeginOriginalRender(dev, true, false))
        {
            dev->DrawPrimitiveUP(D3DPT_LINELIST, (UINT)(lineVerts.size() / 2), lineVerts.data(), sizeof(D3DVertex));
            EndOriginalRender();
        }
    }
} // namespace RocketRenderer