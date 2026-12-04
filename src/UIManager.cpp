#include "UIManager.h"
#include "CursorManager.h"
#include "GameTypes.h"
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

namespace {
bool g_ImGuiInit                  = false;
bool g_ShowInspector              = false;
static int g_SkipFramesAfterReset = 0;

typedef HRESULT (APIENTRY* fnEndScene) (IDirect3DDevice9*);
fnEndScene oEndScene = nullptr;

typedef HRESULT (APIENTRY* fnReset) (IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
fnReset oReset = nullptr;

struct HeavyModel {
    int32_t id;
    uint32_t sizeKB;
    uint8_t imgId;
    uint8_t flags;
};

int CompareHeavyModels (const void* a, const void* b) {
    const HeavyModel* ha = CAST (const HeavyModel*, a);
    const HeavyModel* hb = CAST (const HeavyModel*, b);
    if (hb->sizeKB > ha->sizeKB)
        return 1;
    if (hb->sizeKB < ha->sizeKB)
        return -1;
    return 0;
}

void RenderInspectorUI () {
    if (!g_ShowInspector)
        return;

    ImGui::SetNextWindowSize (ImVec2 (720, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin ("GTA SA Streaming Inspector [F9]", &g_ShowInspector)) {
        ImGui::End ();
        return;
    }

    // 1. ПАМЯТЬ И ОБЩИЕ ФЛАГИ
    size_t memUsed  = READ_MEM (uint32_t, ADDR_MS_MEMORY_USED_BYTES);
    size_t memAvail = READ_MEM (size_t, ADDR_MS_MEMORY_AVAILABLE);
    float memRatio = memAvail > 0 ? CAST (float, memUsed) / CAST (float, memAvail) : 0.0f;

    char overlayBuf[64];
    snprintf (overlayBuf, sizeof (overlayBuf), "%.2f MB / %.2f MB (%.1f%%)",
    memUsed / (1024.0f * 1024.0f), memAvail / (1024.0f * 1024.0f), memRatio * 100.0f);
    ImGui::ProgressBar (memRatio, ImVec2 (-1.0f, 0.0f), overlayBuf);

    ImGui::Text ("Requested: %d | Priority: %u | BigModel: %s | ChannelErr: %d",
    READ_MEM (int32_t, ADDR_MS_NUM_MODELS_REQ), READ_MEM (uint32_t, ADDR_MS_NUM_PRIORITY_REQ),
    READ_MEM (bool, ADDR_MS_LOADING_BIG_MODEL) ? "YES" : "NO",
    READ_MEM (int32_t, ADDR_MS_CHANNEL_ERROR));

    ImGui::Checkbox ("Disable Streaming (ms_disableStreaming)",
    &REF_MEM (bool, ADDR_MS_DISABLE_STREAMING));
    ImGui::Separator ();

    // 2. ВКЛАДКИ ИНСПЕКТОРА
    if (ImGui::BeginTabBar ("InspectorTabs")) {
        // --- ВКЛАДКА 1: КАНАЛЫ ЗАГРУЗКИ ---
        if (ImGui::BeginTabItem ("Channels")) {
            auto* channels = CAST (tStreamingChannel*, ADDR_MS_CHANNEL);
            for (int i = 0; i < 2; ++i) {
                ImGui::PushID (i);
                ImGui::Text ("Channel [%d]: State = %s | Sectors = %d | Tries "
                             "= %d | CdStatus = %d",
                i, GetChannelStateName (channels[i].LoadStatus), channels[i].sectorCount,
                channels[i].totalTries, channels[i].m_nCdStreamStatus);

                if (channels[i].LoadStatus != eChannelState::IDLE) {
                    ImGui::Indent ();
                    for (int s = 0; s < 16; ++s) {
                        int32_t mId = channels[i].modelIds[s];
                        if (mId != -1) {
                            ImGui::Text ("Slot %02d: ID %d (%s) | Offset: %d",
                            s, mId, GetModelTypeName (mId),
                            channels[i].modelStreamingBufferOffsets[s]);
                        }
                    }
                    ImGui::Unindent ();
                }
                ImGui::Separator ();
                ImGui::PopID ();
            }
            ImGui::EndTabItem ();
        }

        // --- ВКЛАДКА 2: СТАТИСТИКА И ТЯЖЕЛЫЕ МОДЕЛИ ---
        if (ImGui::BeginTabItem ("Loaded Models")) {
            static int counts[8] = { 0 };
            static HeavyModel loadedList[RESOURCE_ID_LOADED_LIST_START];
            static size_t loadedCount    = 0;
            static uint32_t lastUpdateMs = 0;

            uint32_t now = GetTickCount ();
            if (now - lastUpdateMs > 300) {
                lastUpdateMs = now;
                memset (counts, 0, sizeof (counts));
                loadedCount = 0;

                auto* infoArray = CAST (CStreamingInfo*, ADDR_MS_INFO_FOR_MODEL);
                for (int32_t id = 0; id < RESOURCE_ID_LOADED_LIST_START; ++id) {
                    if (infoArray[id].m_LoadState == LOADSTATE_LOADED) {
                        if (id < RESOURCE_ID_TXD)
                            counts[0]++;
                        else if (id < RESOURCE_ID_COL)
                            counts[1]++;
                        else if (id < RESOURCE_ID_IPL)
                            counts[2]++;
                        else if (id < RESOURCE_ID_DAT)
                            counts[3]++;
                        else if (id < RESOURCE_ID_IFP)
                            counts[4]++;
                        else if (id < RESOURCE_ID_RRR)
                            counts[5]++;
                        else if (id < RESOURCE_ID_SCM)
                            counts[6]++;
                        else
                            counts[7]++;

                        loadedList[loadedCount++] = { id,
                            (infoArray[id].m_CDSize * 2048) / 1024,
                            infoArray[id].m_ImgID, infoArray[id].m_Flags };
                    }
                }
                qsort (loadedList, loadedCount, sizeof (HeavyModel), CompareHeavyModels);
            }

            auto* files = CAST (tStreamingFileDesc*, ADDR_MS_FILES);
            ImGui::Text ("Loaded -> DFF: %d | TXD: %d | COL: %d | IPL: %d | "
                         "DAT: %d | IFP: %d | RRR: %d | SCM: %d",
            counts[0], counts[1], counts[2], counts[3], counts[4], counts[5],
            counts[6], counts[7]);

            // Внутри вкладки "Loaded Models" перед таблицей HeavyTable:
            if (ImGui::Button ("Free 32 MB")) {
                StreamingCore::RequestMakeSpace (32 * 1024 * 1024);
            }
            ImGui::SameLine ();
            if (ImGui::Button ("Free 64 MB")) {
                StreamingCore::RequestMakeSpace (64 * 1024 * 1024);
            }
            ImGui::SameLine ();
            if (ImGui::Button ("Clean All Unused")) {
                StreamingCore::RequestCleanAllUnused ();
            }
            ImGui::Separator ();

            if (ImGui::BeginTable ("HeavyTable", 5,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn ("Model ID");
                ImGui::TableSetupColumn ("Type");
                ImGui::TableSetupColumn ("Size (KB)");
                ImGui::TableSetupColumn ("Archive");
                ImGui::TableSetupColumn ("Action");
                ImGui::TableHeadersRow ();

                size_t limit = loadedCount < 100 ? loadedCount : 100;
                for (size_t i = 0; i < limit; ++i) {
                    const HeavyModel& item = loadedList[i];
                    ImGui::TableNextRow ();
                    ImGui::TableSetColumnIndex (0);
                    ImGui::Text ("%d", item.id);
                    ImGui::TableSetColumnIndex (1);
                    ImGui::Text ("%s", GetModelTypeName (item.id));
                    ImGui::TableSetColumnIndex (2);
                    ImGui::Text ("%u KB", item.sizeKB);
                    ImGui::TableSetColumnIndex (3);
                    ImGui::Text ("%s", item.imgId < 8 ? files[item.imgId].Name : "N/A");
                    ImGui::TableSetColumnIndex (4);

                    ImGui::PushID (item.id);
                    bool isProtected = (item.flags & 0x0E) != 0;
                    if (isProtected) {
                        ImGui::TextDisabled ("Locked");
                    }
                    ImGui::PopID ();
                }
                ImGui::EndTable ();
            }
            ImGui::EndTabItem ();
        }

        // --- ВКЛАДКА 3: LIVE LOG ---
        if (ImGui::BeginTabItem ("Live Stream Log")) {
            ImGui::Checkbox ("Pause Log", &StreamingCore::g_PauseLog);
            ImGui::SameLine ();
            ImGui::Checkbox ("Filter Spam", &StreamingCore::g_FilterDuplicates);
            if (ImGui::Button ("Clear")) {
                std::lock_guard<std::mutex> lock (StreamingCore::g_LogMutex);
                StreamingCore::g_LogCount = 0;
            }

            if (ImGui::BeginChild ("LogScroll", ImVec2 (0, 0), true)) {
                std::lock_guard<std::mutex> lock (StreamingCore::g_LogMutex);
                for (size_t i = StreamingCore::g_LogCount; i > 0; --i) {
                    const StreamLogEntry& entry = StreamingCore::g_StreamLogs[i - 1];
                    ImGui::Text (
                    "[%u] %-7s | ID: %-5d (%s) | Size: %4zu KB | Flags: 0x%X",
                    entry.timeMs, entry.action, entry.modelId,
                    GetModelTypeName (entry.modelId), entry.sizeKB, entry.flags);
                }
            }
            ImGui::EndChild ();
            ImGui::EndTabItem ();
        }
        ImGui::EndTabBar ();
    }
    ImGui::End ();
}

HRESULT APIENTRY hkEndScene (IDirect3DDevice9* pDevice) {
    HWND hWnd = **reinterpret_cast<HWND**> (0xC17054);

    // Если окно свернуто или не в фокусе — принудительно закрываем меню и выходим
    if (!hWnd || IsIconic (hWnd) || GetForegroundWindow () != hWnd) {
        if (g_ShowInspector) {
            g_ShowInspector = false;
            CursorManager::Update (hWnd, false);
        }
        return oEndScene (pDevice);
    }

    // Обработка F9 / Insert
    static bool keyDown = false;
    bool isPressed      = ((GetAsyncKeyState (VK_F9) & 0x8000) != 0) ||
    ((GetAsyncKeyState (VK_INSERT) & 0x8000) != 0);
    if (isPressed && !keyDown) {
        g_ShowInspector = !g_ShowInspector;
    }
    keyDown = isPressed;

    // Если меню закрыто — вообще не инициализируем и не трогаем ImGui и D3D9!
    if (!g_ShowInspector) {
        if (g_ImGuiInit) {
            CursorManager::Update (hWnd, false);
        }
        return oEndScene (pDevice);
    }

    // Инициализация ImGui произойдет только при первом нажатии F9
    if (!g_ImGuiInit) {
        ImGui::CreateContext ();
        ImGuiIO& io    = ImGui::GetIO ();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

        ImGui::StyleColorsDark ();
        ImGui_ImplDX9_Init (pDevice);
        g_ImGuiInit = true;
    }

    if (pDevice->TestCooperativeLevel () == D3D_OK) {
        ImGuiIO& io = ImGui::GetIO ();
        RECT rect{};
        GetClientRect (hWnd, &rect);
        io.DisplaySize = ImVec2 (static_cast<float> (rect.right - rect.left),
        static_cast<float> (rect.bottom - rect.top));

        static uint64_t lastTime = 0;
        uint64_t now             = GetTickCount64 ();
        io.DeltaTime = lastTime > 0 ? static_cast<float> (now - lastTime) / 1000.0f :
                                      (1.0f / 60.0f);
        if (io.DeltaTime <= 0.0f)
            io.DeltaTime = 1.0f / 60.0f;
        lastTime = now;

        // CursorManager сам обновит io.MousePos, io.MouseDown и io.MouseDrawCursor
        CursorManager::Update (hWnd, true);

        ImGui_ImplDX9_NewFrame ();
        ImGui::NewFrame ();
        RenderInspectorUI ();
        ImGui::EndFrame ();
        ImGui::Render ();

        ImGui_ImplDX9_RenderDrawData (ImGui::GetDrawData ());
    }


    return oEndScene (pDevice);
}

HRESULT APIENTRY hkReset (IDirect3DDevice9* pDevice,
D3DPRESENT_PARAMETERS* pPresentationParameters) {
    g_ShowInspector = false;
    if (g_ImGuiInit) {
        ImGui_ImplDX9_InvalidateDeviceObjects ();
    }
    return oReset (pDevice, pPresentationParameters);
}

} // namespace

namespace UIManager {
void InitHooks (IDirect3DDevice9* pDevice) {
    if (!pDevice)
        return;
    void** vTable = *CAST (void***, pDevice);
    MH_CreateHook (vTable[42], CAST (void*, &hkEndScene), CAST (void**, &oEndScene));
    MH_CreateHook (vTable[16], CAST (void*, &hkReset), CAST (void**, &oReset));
}


void Shutdown () {
    if (g_ImGuiInit) {
        ImGui_ImplDX9_Shutdown ();
        ImGui::DestroyContext ();
        g_ImGuiInit = false;
    }
}


bool IsVisible () {
    return g_ShowInspector;
}
} // namespace UIManager