#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include "MinHook.h"

constexpr uint8_t TINT_ALPHA = 250;

struct RwRGBA {
    uint8_t red, green, blue, alpha;
};

struct RwTexture {
    void* raster;       // +0x00
    void* dict;         // +0x04
    void* lInDictionary;// +0x08
    uint32_t refCount;  // +0x0C
    char firstChar;     // +0x10
};

struct RpMaterial {
    RwTexture* texture; // +0x00
    RwRGBA color;       // +0x04
};

struct RpMaterialList {
    RpMaterial** materials; // +0x00
    int32_t numMaterials;   // +0x04
    int32_t space;          // +0x08
};

struct RpGeometry {
    uint32_t rwObj0;        // +0x00
    uint32_t rwObj1;        // +0x04
    uint32_t flags;         // +0x08
    uint32_t pad0;          // +0x0C
    uint32_t pad1;          // +0x10
    uint32_t pad2;          // +0x14
    uint32_t pad3;          // +0x18
    uint32_t pad4;          // +0x1C
    RpMaterialList matList; // +0x20
};

struct RpAtomic {
    void* object;           // +0x00
    void* parentFrame;      // +0x04
    uint32_t pad0;          // +0x08
    uint32_t pad1;          // +0x0C
    uint32_t pad2;          // +0x10
    uint32_t pad3;          // +0x14
    RpGeometry* geometry;   // +0x18
    uint32_t pad4;          // +0x1C
    uint32_t pad5;          // +0x20
    uint32_t pad6;          // +0x24
    uint32_t pad7;          // +0x28
    uint32_t pad8;          // +0x2C
    uint32_t pad9;          // +0x30
    uint32_t pad10;         // +0x34
    uint32_t pad11;         // +0x38
    void* clump;            // +0x3C (RpClump* родительской машины)
};

// Смещения из ваших скриншотов IDA (RxD3D9ResEntryHeader и RxD3D9InstanceData)
struct RxD3D9VertexStream {
    IDirect3DVertexBuffer9* vertexBuffer; // +0x00
    uint32_t offset;                      // +0x04
    uint32_t stride;                      // +0x08
    uint32_t geometryFlags;               // +0x0C
};

struct RxD3D9ResEntryHeader {
    int32_t serialNumber;                 // +0x00
    uint32_t numMeshes;                   // +0x04
    IDirect3DIndexBuffer9* indexBuffer;   // +0x08
    int32_t primType;                     // +0x0C
    RxD3D9VertexStream stream0;           // +0x10
    RxD3D9VertexStream stream1;           // +0x20
    int32_t useOffsets;                   // +0x30
    void* vertexDeclaration;              // +0x34
    int32_t totalNumIndex;                // +0x38
    int32_t totalNumVertex;               // +0x3C
};

struct RxD3D9InstanceData {
    int32_t numIndex;                     // +0x00
    int32_t minVert;                      // +0x04
    RpMaterial* material;                 // +0x08
    int32_t vertexAlpha;                  // +0x0C
    void* vertexShader;                   // +0x10
    uint32_t baseIndex;                   // +0x14
    uint32_t numVertices;                 // +0x18
    uint32_t startIndex;                  // +0x1C
    uint32_t numPrimitives;               // +0x20
};

// --- Функции и смещения GTA SA 1.0 US ---
using FindPlayerVehicle_t = void* (__cdecl*)(int playerIndex, bool includeRemote);
auto FindPlayerVehicle = reinterpret_cast<FindPlayerVehicle_t>(0x56E0D0);

using RwD3D9SetMaterial_t = int (__cdecl*)(void* mat);
auto RwD3D9SetMaterial = reinterpret_cast<RwD3D9SetMaterial_t>(0x7FC430);

void* GetVehicleClump(void* vehicle) {
    if (!vehicle) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(vehicle) + 0x18);
}

const char* GetFrameName(void* frame) {
    if (!frame) return "";
    return reinterpret_cast<const char*>(reinterpret_cast<uintptr_t>(frame) + 0xAC);
}

// --- Кеш разделённых мешей (заднее стекло отдельно от фар) ---
struct SplitMeshData {
    IDirect3DIndexBuffer9* splitIB = nullptr;
    uint32_t frontStartIndex = 0;
    uint32_t frontPrimCount  = 0;
    uint32_t rearStartIndex  = 0;
    uint32_t rearPrimCount   = 0;
    bool valid = false;
};

std::unordered_map<RxD3D9InstanceData*, SplitMeshData> g_SplitMeshCache;

// Построение разделённого буфера индексов по координате Y (один раз для модели)
SplitMeshData& GetOrBuildSplitMesh(RxD3D9ResEntryHeader* header, RxD3D9InstanceData* mesh) {
    auto it = g_SplitMeshCache.find(mesh);
    if (it != g_SplitMeshCache.end()) {
        return it->second;
    }

    SplitMeshData data;
    auto* vb = header->stream0.vertexBuffer;
    auto* ib = header->indexBuffer;
    uint32_t stride = header->stream0.stride;

    if (!vb || !ib || stride < 12 || mesh->numPrimitives == 0) {
        g_SplitMeshCache.emplace(mesh, data);
        return g_SplitMeshCache.at(mesh);
    }

    void* pVertsRaw = nullptr;
    uint16_t* pIndices = nullptr;

    if (SUCCEEDED(vb->Lock(0, 0, &pVertsRaw, D3DLOCK_READONLY))) {
        if (SUCCEEDED(ib->Lock(0, 0, reinterpret_cast<void**>(&pIndices), D3DLOCK_READONLY))) {
            uint8_t* pVertBytes = static_cast<uint8_t*>(pVertsRaw) + header->stream0.offset;
            std::vector<uint16_t> frontIndices;
            std::vector<uint16_t> rearIndices;

            auto processTri = [&](uint16_t i0, uint16_t i1, uint16_t i2) {
                uint32_t vIdx0 = mesh->baseIndex + i0;
                uint32_t vIdx1 = mesh->baseIndex + i1;
                uint32_t vIdx2 = mesh->baseIndex + i2;

                // Координата Y находится по смещению +0x04 от начала вершины (float x, y, z)
                float y0 = *reinterpret_cast<float*>(pVertBytes + vIdx0 * stride + 4);
                float y1 = *reinterpret_cast<float*>(pVertBytes + vIdx1 * stride + 4);
                float y2 = *reinterpret_cast<float*>(pVertBytes + vIdx2 * stride + 4);
                float avgY = (y0 + y1 + y2) / 3.0f;

                if (avgY <= 0.0f) {
                    // Задняя часть кузова (Y <= 0) -> заднее стекло
                    rearIndices.push_back(i0);
                    rearIndices.push_back(i1);
                    rearIndices.push_back(i2);
                } else {
                    // Передняя часть кузова (Y > 0) -> передние фары
                    frontIndices.push_back(i0);
                    frontIndices.push_back(i1);
                    frontIndices.push_back(i2);
                }
            };

            if (header->primType == D3DPT_TRIANGLELIST) {
                for (uint32_t p = 0; p < mesh->numPrimitives; ++p) {
                    uint32_t base = mesh->startIndex + p * 3;
                    processTri(*(pIndices + base + 0), *(pIndices + base + 1), *(pIndices + base + 2));
                }
            } else if (header->primType == D3DPT_TRIANGLESTRIP) {
                for (uint32_t p = 0; p < mesh->numPrimitives; ++p) {
                    uint32_t base = mesh->startIndex + p;
                    uint16_t i0 = *(pIndices + base + 0);
                    uint16_t i1 = *(pIndices + base + 1);
                    uint16_t i2 = *(pIndices + base + 2);
                    if (i0 == i1 || i1 == i2 || i0 == i2) continue; // вырожденный треугольник стрипа
                    if (p % 2 == 0) processTri(i0, i1, i2);
                    else processTri(i1, i0, i2);
                }
            }

            ib->Unlock();

            // Собираем единый D3DPT_TRIANGLELIST буфер: сначала фары, затем заднее стекло
            std::vector<uint16_t> combined;
            combined.reserve(frontIndices.size() + rearIndices.size());
            combined.insert(combined.end(), frontIndices.begin(), frontIndices.end());
            combined.insert(combined.end(), rearIndices.begin(), rearIndices.end());

            if (!combined.empty()) {
                IDirect3DDevice9* device = nullptr;
                if (SUCCEEDED(ib->GetDevice(&device)) && device) {
                    UINT byteSize = static_cast<UINT>(combined.size() * sizeof(uint16_t));
                    if (SUCCEEDED(device->CreateIndexBuffer(byteSize, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &data.splitIB, nullptr))) {
                        void* pDst = nullptr;
                        if (SUCCEEDED(data.splitIB->Lock(0, byteSize, &pDst, 0))) {
                            memcpy(pDst, combined.data(), byteSize);
                            data.splitIB->Unlock();

                            data.frontStartIndex = 0;
                            data.frontPrimCount  = static_cast<uint32_t>(frontIndices.size() / 3);
                            data.rearStartIndex  = static_cast<uint32_t>(frontIndices.size());
                            data.rearPrimCount   = static_cast<uint32_t>(rearIndices.size() / 3);
                            data.valid = true;
                        }
                    }
                    device->Release();
                }
            }
        }
        vb->Unlock();
    }

    g_SplitMeshCache.emplace(mesh, data);
    return g_SplitMeshCache.at(mesh);
}

// --- Состояние кадра ---
struct SavedMat {
    RpMaterial* mat;
    RwRGBA color;
};

std::vector<SavedMat> g_FrameSavedMats;
std::unordered_set<void*> g_ChassisSplitSurfProps;
bool g_NextMeshIsChassisSplit = false;
// --- 1. Хук на RenderVehicleHiDetailAlphaCB (0x733F80) ---
using RenderCB_t = RpAtomic* (__cdecl*)(RpAtomic* atomic);
RenderCB_t Orig_RenderHiDetailAlpha = nullptr;

RpAtomic* __cdecl Hook_RenderHiDetailAlpha(RpAtomic* atomic) {
    if (!atomic || !atomic->geometry) {
        return Orig_RenderHiDetailAlpha(atomic);
    }

    // ЧАСТЬ 1: Тонируем ТОЛЬКО машину локального игрока
    void* playerVeh = FindPlayerVehicle(-1, false);
    void* playerClump = GetVehicleClump(playerVeh);
    if (!playerClump || atomic->clump != playerClump) {
        return Orig_RenderHiDetailAlpha(atomic);
    }

    const char* frameName = GetFrameName(atomic->parentFrame);
    bool isWindowFrame = (strstr(frameName, "windscreen") != nullptr || strstr(frameName, "door_") != nullptr);
    bool isChassis     = (strstr(frameName, "chassis") != nullptr);

    if (!isWindowFrame && !isChassis) {
        return Orig_RenderHiDetailAlpha(atomic);
    }

    auto& matList = atomic->geometry->matList;
    if (matList.materials && matList.numMaterials > 0 && matList.numMaterials < 256) {
        for (int32_t i = 0; i < matList.numMaterials; ++i) {
            if (isChassis && i < matList.numMaterials - 2) {
                continue;
            }

            RpMaterial* mat = matList.materials[i];
            if (!mat || !mat->texture) continue;

            const char* texName = &mat->texture->firstChar;
            bool isGenericTex = (strstr(texName, "generic") != nullptr);
            bool isWhiteGlass = (mat->color.red == 255 && mat->color.green == 255 && mat->color.blue == 255);

            if (isGenericTex && isWhiteGlass && mat->color.alpha == 128) {
                if (isWindowFrame) {
                    // Лобовое и двери тонируем целиком
                    g_FrameSavedMats.push_back({ mat, mat->color });
                    mat->color.red   = 1;
                    mat->color.green = 1;
                    mat->color.blue  = 1;
                    mat->color.alpha = TINT_ALPHA;
                } else if (isChassis) {
                    // Для кузова (заднее стекло + фары) помечаем материал для разделения по оси Y
                    void* surfPropsPtr = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(mat) + 0x0C);
                    g_ChassisSplitSurfProps.insert(surfPropsPtr);
                }
            }
        }
    }

    return Orig_RenderHiDetailAlpha(atomic);
}

// --- 2. Хук на SetupD3D9Material (0x5DA790) ---
using SetupD3D9Material_t = int (__cdecl*)(void* surfProps, RwRGBA* color, int flags, float spec, float power);
SetupD3D9Material_t Orig_SetupD3D9Material = nullptr;

int __cdecl Hook_SetupD3D9Material(void* surfProps, RwRGBA* color, int flags, float spec, float power) {
    g_NextMeshIsChassisSplit = (surfProps && g_ChassisSplitSurfProps.count(surfProps) > 0);
    return Orig_SetupD3D9Material(surfProps, color, flags, spec, power);
}

// --- 3. Хук на Render::Obj::Lighting (0x5DA6A0) ---
// ЧАСТЬ 2: Разделяем отрисовку фар (Y > 0) и заднего стекла (Y <= 0)
using RenderObjLighting_t = HRESULT (__cdecl*)(RxD3D9ResEntryHeader* header, RxD3D9InstanceData* mesh, char flags, void* texture);
RenderObjLighting_t Orig_RenderObjLighting = nullptr;

HRESULT __cdecl Hook_RenderObjLighting(RxD3D9ResEntryHeader* header, RxD3D9InstanceData* mesh, char flags, void* texture) {
    if (g_NextMeshIsChassisSplit && header && mesh) {
        g_NextMeshIsChassisSplit = false;
        SplitMeshData& split = GetOrBuildSplitMesh(header, mesh);

        if (split.valid && split.splitIB) {
            IDirect3DDevice9* device = nullptr;
            if (SUCCEEDED(split.splitIB->GetDevice(&device)) && device) {
                int32_t origPrimType   = header->primType;
                uint32_t origStart     = mesh->startIndex;
                uint32_t origPrims     = mesh->numPrimitives;

                header->primType = D3DPT_TRIANGLELIST;
                device->SetIndices(split.splitIB);

                // Проход 1: Рисуем передние фары (Y > 0) со стандартным прозрачным материалом
                if (split.frontPrimCount > 0) {
                    mesh->startIndex    = split.frontStartIndex;
                    mesh->numPrimitives = split.frontPrimCount;
                    Orig_RenderObjLighting(header, mesh, flags, texture);
                }

                // Проход 2: Меняем D3DMATERIAL9 на черную тонировку и рисуем заднее стекло (Y <= 0)
                if (split.rearPrimCount > 0) {
                    float* d3dMat = reinterpret_cast<float*>(0x8D12D8);
                    float origR = *(d3dMat + 0), origG = *(d3dMat + 1), origB = *(d3dMat + 2), origA = *(d3dMat + 3);
                    float origAmbR = *(d3dMat + 4), origAmbG = *(d3dMat + 5), origAmbB = *(d3dMat + 6);

                    *(d3dMat + 0) = 0.0f;
                    *(d3dMat + 1) = 0.0f;
                    *(d3dMat + 2) = 0.0f;
                    *(d3dMat + 3) = TINT_ALPHA / 255.0f;
                    *(d3dMat + 4) = 0.0f;
                    *(d3dMat + 5) = 0.0f;
                    *(d3dMat + 6) = 0.0f;
                    RwD3D9SetMaterial(reinterpret_cast<void*>(0x8D12D8));

                    mesh->startIndex    = split.rearStartIndex;
                    mesh->numPrimitives = split.rearPrimCount;
                    Orig_RenderObjLighting(header, mesh, flags, texture);

                    // Восстанавливаем D3DMATERIAL9
                    *(d3dMat + 0) = origR; *(d3dMat + 1) = origG; *(d3dMat + 2) = origB; *(d3dMat + 3) = origA;
                    *(d3dMat + 4) = origAmbR; *(d3dMat + 5) = origAmbG; *(d3dMat + 6) = origAmbB;
                    RwD3D9SetMaterial(reinterpret_cast<void*>(0x8D12D8));
                }

                // Восстанавливаем оригинальные параметры меша и буфер индексов
                mesh->startIndex    = origStart;
                mesh->numPrimitives = origPrims;
                device->SetIndices(header->indexBuffer);
                header->primType = origPrimType;
                device->Release();
                return S_OK;
            }
        }
    }

    g_NextMeshIsChassisSplit = false;
    return Orig_RenderObjLighting(header, mesh, flags, texture);
}

// --- 4. Хук на CVisibilityPlugins::RenderAlphaAtomics (0x733E90) ---
using RenderAlphaAtomics_t = void (__cdecl*)();
RenderAlphaAtomics_t Orig_RenderAlphaAtomics = nullptr;

void __cdecl Hook_RenderAlphaAtomics() {
    Orig_RenderAlphaAtomics();

    for (auto& s : g_FrameSavedMats) {
        s.mat->color = s.color;
    }
    g_FrameSavedMats.clear();
    g_ChassisSplitSurfProps.clear();
}

// --- Инициализация и выгрузка плагина ---
DWORD WINAPI InitThread(LPVOID) {
    if (MH_Initialize() != MH_OK) return 1;

    MH_CreateHook((void*)0x733F80, &Hook_RenderHiDetailAlpha, (LPVOID*)&Orig_RenderHiDetailAlpha);
    MH_CreateHook((void*)0x5DA790, &Hook_SetupD3D9Material, (LPVOID*)&Orig_SetupD3D9Material);
    MH_CreateHook((void*)0x5DA6A0, &Hook_RenderObjLighting, (LPVOID*)&Orig_RenderObjLighting);
    MH_CreateHook((void*)0x733E90, &Hook_RenderAlphaAtomics, (LPVOID*)&Orig_RenderAlphaAtomics);
    MH_EnableHook(MH_ALL_HOOKS);

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        for (auto& kv : g_SplitMeshCache) {
            if (kv.second.splitIB) kv.second.splitIB->Release();
        }
        g_SplitMeshCache.clear();
    }
    return TRUE;
}
