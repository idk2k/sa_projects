#include "windows.h"
#include "cstdint"
#include "cstring"
#include "cmath"
#include "cstdio"
#include "vector"
#include "array"
#include "deque"
#include "string"
#include "mutex"
#include "algorithm"
#include "d3d9.h"
#include "CursorManager.h"

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

#pragma comment(lib, "d3d9.lib")

// =========================================================
// МАКРОСЫ БЕЗ УГЛОВЫХ СКОБОК (ЗАЩИТА ОТ ФИЛЬТРА БРАУЗЕРА)
// =========================================================
#define CAST(T, expr) ((T)(expr))
#define READ_MEM(T, addr) (*((T *)(addr)))
#define REF_MEM(T, addr) (*((T *)(addr)))

typedef std::lock_guard<std::mutex> MutexLock;

// =========================================================
// АДРЕСА GTA SA 1.0 US
// =========================================================
constexpr uintptr_t ADDR_HWND = 0xC97C1C;
constexpr uintptr_t ADDR_D3D9_DEVICE = 0xC97C28;

constexpr uintptr_t ADDR_MS_MEMORY_AVAILABLE = 0x8A5A80;
constexpr uintptr_t ADDR_MS_FILES = 0x8E48D8;
constexpr uintptr_t ADDR_MS_LOADING_BIG_MODEL = 0x8E4A58;
constexpr uintptr_t ADDR_MS_CHANNEL = 0x8E4A60;
constexpr uintptr_t ADDR_MS_CHANNEL_ERROR = 0x8E4B90;
constexpr uintptr_t ADDR_MS_NUM_PRIORITY_REQ = 0x8E4BA0;
constexpr uintptr_t ADDR_MS_MEMORY_USED_BYTES = 0x8E4CB4;
constexpr uintptr_t ADDR_MS_NUM_MODELS_REQ = 0x8E4CB8;
constexpr uintptr_t ADDR_MS_INFO_FOR_MODEL = 0x8E4CC0;
constexpr uintptr_t ADDR_MS_DISABLE_STREAMING = 0x9654B0;

constexpr uintptr_t FUNC_REQUEST_MODEL = 0x4087E0;
constexpr uintptr_t FUNC_CONVERT_BUFFER_TO_OBJ = 0x40C6B0;
constexpr uintptr_t FUNC_REMOVE_MODEL = 0x4089A0;

// =========================================================
// СТРУКТУРЫ И ПЕРЕЧИСЛЕНИЯ CSTREAMING
// =========================================================
enum eResourceFirstID : int32_t
{
    RESOURCE_ID_DFF = 0,
    RESOURCE_ID_TXD = 20000,
    RESOURCE_ID_COL = 25000,
    RESOURCE_ID_IPL = 25255,
    RESOURCE_ID_DAT = 25511,
    RESOURCE_ID_IFP = 25575,
    RESOURCE_ID_RRR = 25755,
    RESOURCE_ID_SCM = 26230,
    RESOURCE_ID_LOADED_LIST_START = 26312,
    RESOURCE_ID_TOTAL = 26316
};

enum class eChannelState : int32_t
{
    IDLE = 0,
    READING = 1,
    STARTED = 2,
    ERR = 3
};

enum eStreamingLoadState : uint8_t
{
    LOADSTATE_NOT_LOADED = 0,
    LOADSTATE_LOADED = 1,
    LOADSTATE_REQUESTED = 2,
    LOADSTATE_READING = 3,
    LOADSTATE_FINISHING = 4
};

#pragma pack(push, 1)
struct tStreamingFileDesc
{
    char Name[40];
    bool IsNotPlayerImg;
    uint8_t _pad[3];
    uint32_t StreamHandle;
};
static_assert(sizeof(tStreamingFileDesc) == 0x30, "Invalid tStreamingFileDesc size");

struct tStreamingChannel
{
    int32_t modelIds[16];
    int32_t modelStreamingBufferOffsets[16];
    eChannelState LoadStatus;
    int32_t loadingLevel;
    uint32_t pos;
    int32_t sectorCount;
    int32_t totalTries;
    int32_t m_nCdStreamStatus;
};
static_assert(sizeof(tStreamingChannel) == 0x98, "Invalid tStreamingChannel size");

struct CStreamingInfo
{
    int16_t m_NextIndex;
    int16_t m_PrevIndex;
    int16_t m_NextIndexOnCd;
    uint8_t m_Flags;
    uint8_t m_ImgID;
    uint32_t m_CDOffset;
    uint32_t m_CDSize;
    eStreamingLoadState m_LoadState;
    uint8_t _pad[3];
};
static_assert(sizeof(CStreamingInfo) == 0x14, "Invalid CStreamingInfo size");
#pragma pack(pop)

const char *GetModelTypeName(int32_t id)
{
    if (id < RESOURCE_ID_TXD)
        return "DFF";
    if (id < RESOURCE_ID_COL)
        return "TXD";
    if (id < RESOURCE_ID_IPL)
        return "COL";
    if (id < RESOURCE_ID_DAT)
        return "IPL";
    if (id < RESOURCE_ID_IFP)
        return "DAT";
    if (id < RESOURCE_ID_RRR)
        return "IFP";
    if (id < RESOURCE_ID_SCM)
        return "RRR";
    if (id < RESOURCE_ID_LOADED_LIST_START)
        return "SCM";
    return "SYS";
}

const char *GetChannelStateName(eChannelState state)
{
    switch (state)
    {
    case eChannelState::IDLE:
        return "IDLE";
    case eChannelState::READING:
        return "READING";
    case eChannelState::STARTED:
        return "STARTED (Big)";
    case eChannelState::ERR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

// =========================================================
// ЛОГГЕР СОБЫТИЙ СТРИМИНГА
// =========================================================
struct StreamLogEntry
{
    uint32_t timeMs;
    const char *action;
    int32_t modelId;
    int32_t flags;
    size_t sizeKB;
};

std::mutex g_LogMutex;
StreamLogEntry g_StreamLogs[300];
size_t g_LogCount = 0;
bool g_PauseLog = false;
bool g_FilterDuplicates = true; // Рядом с g_PauseLog
constexpr size_t MAX_LOG_ENTRIES = 300;

int g_SkipMouseFrames = 0;

void PushStreamLog(const char *action, int32_t modelId, int32_t flags = 0)
{
    if (g_PauseLog || modelId < 0 || modelId >= RESOURCE_ID_LOADED_LIST_START)
        return;

    auto *infoArray = CAST(CStreamingInfo *, ADDR_MS_INFO_FOR_MODEL);
    size_t sizeKB = (infoArray[modelId].m_CDSize * 2048) / 1024;

    g_LogMutex.lock();

    if (g_FilterDuplicates)
    {
        size_t checkStart = g_LogCount > 15 ? g_LogCount - 15 : 0;
        for (size_t i = checkStart; i < g_LogCount; ++i)
        {
            if (g_StreamLogs[i].modelId == modelId && strcmp(g_StreamLogs[i].action, action) == 0)
            {
                g_LogMutex.unlock();
                return;
            }
        }
    }

    if (g_LogCount >= MAX_LOG_ENTRIES)
    {
        memmove(&g_StreamLogs[0], &g_StreamLogs[1], (MAX_LOG_ENTRIES - 1) * sizeof(StreamLogEntry));
        g_LogCount = MAX_LOG_ENTRIES - 1;
    }
    g_StreamLogs[g_LogCount++] = {GetTickCount(), action, modelId, flags, sizeKB};
    g_LogMutex.unlock();
}

// =========================================================
// ХУКИ CSTREAMING
// =========================================================
typedef void(__cdecl *fnRequestModel)(int32_t modelId, int32_t flags);
fnRequestModel oRequestModel = nullptr;
void __cdecl hkRequestModel(int32_t modelId, int32_t flags)
{
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START)
    {
        auto *infoArray = CAST(CStreamingInfo *, ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState == LOADSTATE_NOT_LOADED)
        {
            PushStreamLog("REQUEST", modelId, flags);
        }
    }
    oRequestModel(modelId, flags);
}

typedef bool(__cdecl *fnConvertBufferToObject)(uint8_t *pFileBuffer, int32_t modelId);
fnConvertBufferToObject oConvertBufferToObject = nullptr;
bool __cdecl hkConvertBufferToObject(uint8_t *pFileBuffer, int32_t modelId)
{
    PushStreamLog("CONVERT", modelId);
    return oConvertBufferToObject(pFileBuffer, modelId);
}

typedef void(__cdecl *fnRemoveModel)(int32_t modelId);
fnRemoveModel oRemoveModel = nullptr;
void __cdecl hkRemoveModel(int32_t modelId)
{
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START)
    {
        auto *infoArray = CAST(CStreamingInfo *, ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState != LOADSTATE_NOT_LOADED)
        {
            PushStreamLog("REMOVE", modelId);
        }
    }
    oRemoveModel(modelId);
}

// =========================================================
// D3D9 & IMGUI РЕНДЕР
// =========================================================
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

bool g_ImGuiInit = false;
bool g_ShowInspector = false;
WNDPROC oWndProc = nullptr;

// Добавь эту функцию перед hkWndProc
void WriteDebugLog(const char *fmt, ...)
{
    FILE *f = nullptr;
    fopen_s(&f, "StreamingInspector.log", "a");
    if (f)
    {
        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        fprintf(f, "\n");
        va_end(args);
        fclose(f);
    }
}

LRESULT CALLBACK hkWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_ImGuiInit && g_ShowInspector)
    {
        if (msg != WM_MOUSEMOVE && (msg < WM_MOUSEFIRST || msg > WM_MOUSELAST))
        {
            if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
                return true;
        }
    }
    return CallWindowProcA(oWndProc, hWnd, msg, wParam, lParam);
}

struct HeavyModel
{
    int32_t id;
    uint32_t sizeKB;
    uint8_t imgId;
    uint8_t flags;
};

int CompareHeavyModels(const void *a, const void *b)
{
    const HeavyModel *ha = CAST(const HeavyModel *, a);
    const HeavyModel *hb = CAST(const HeavyModel *, b);
    if (hb->sizeKB > ha->sizeKB)
        return 1;
    if (hb->sizeKB < ha->sizeKB)
        return -1;
    return 0;
}

void RenderInspectorUI()
{
    if (!g_ShowInspector)
        return;

    ImGui::SetNextWindowSize(ImVec2(720, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("GTA SA Streaming Inspector [F9]", &g_ShowInspector))
    {
        ImGui::End();
        return;
    }

    // 1. ПАМЯТЬ И ОБЩИЕ ФЛАГИ
    size_t memUsed = READ_MEM(uint32_t, ADDR_MS_MEMORY_USED_BYTES);
    size_t memAvail = READ_MEM(size_t, ADDR_MS_MEMORY_AVAILABLE);
    float memRatio = memAvail > 0 ? CAST(float, memUsed) / CAST(float, memAvail) : 0.0f;

    char overlayBuf[64];
    snprintf(overlayBuf, sizeof(overlayBuf), "%.2f MB / %.2f MB (%.1f%%)",
             memUsed / (1024.0f * 1024.0f), memAvail / (1024.0f * 1024.0f), memRatio * 100.0f);
    ImGui::ProgressBar(memRatio, ImVec2(-1.0f, 0.0f), overlayBuf);

    ImGui::Text("Requested: %d | Priority: %u | BigModel: %s | ChannelErr: %d",
                READ_MEM(int32_t, ADDR_MS_NUM_MODELS_REQ),
                READ_MEM(uint32_t, ADDR_MS_NUM_PRIORITY_REQ),
                READ_MEM(bool, ADDR_MS_LOADING_BIG_MODEL) ? "YES" : "NO",
                READ_MEM(int32_t, ADDR_MS_CHANNEL_ERROR));

    ImGui::Checkbox("Disable Streaming (ms_disableStreaming)", &REF_MEM(bool, ADDR_MS_DISABLE_STREAMING));
    ImGui::Separator();

    // 2. ВКЛАДКИ ИНСПЕКТОРА
    if (ImGui::BeginTabBar("InspectorTabs"))
    {
        // --- ВКЛАДКА 1: КАНАЛЫ ЗАГРУЗКИ ---
        if (ImGui::BeginTabItem("Channels"))
        {
            auto *channels = CAST(tStreamingChannel *, ADDR_MS_CHANNEL);
            for (int i = 0; i < 2; ++i)
            {
                ImGui::PushID(i);
                ImGui::Text("Channel [%d]: State = %s | Sectors = %d | Tries = %d | CdStatus = %d",
                            i, GetChannelStateName(channels[i].LoadStatus),
                            channels[i].sectorCount, channels[i].totalTries, channels[i].m_nCdStreamStatus);

                if (channels[i].LoadStatus != eChannelState::IDLE)
                {
                    ImGui::Indent();
                    for (int s = 0; s < 16; ++s)
                    {
                        int32_t mId = channels[i].modelIds[s];
                        if (mId != -1)
                        {
                            ImGui::Text("Slot %02d: ID %d (%s) | Offset: %d",
                                        s, mId, GetModelTypeName(mId), channels[i].modelStreamingBufferOffsets[s]);
                        }
                    }
                    ImGui::Unindent();
                }
                ImGui::Separator();
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        // --- ВКЛАДКА 2: СТАТИСТИКА И ТЯЖЕЛЫЕ МОДЕЛИ ---
        if (ImGui::BeginTabItem("Loaded Models"))
        {
            static int counts[8] = {0};
            static HeavyModel loadedList[RESOURCE_ID_LOADED_LIST_START];
            static size_t loadedCount = 0;
            static uint32_t lastUpdateMs = 0;

            uint32_t now = GetTickCount();
            if (now - lastUpdateMs > 300)
            { // Обновляем список раз в 300 мс вместо каждого кадра
                lastUpdateMs = now;
                memset(counts, 0, sizeof(counts));
                loadedCount = 0;

                auto *infoArray = CAST(CStreamingInfo *, ADDR_MS_INFO_FOR_MODEL);
                for (int32_t id = 0; id < RESOURCE_ID_LOADED_LIST_START; ++id)
                {
                    if (infoArray[id].m_LoadState == LOADSTATE_LOADED)
                    {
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

                        loadedList[loadedCount++] = {
                            id,
                            (infoArray[id].m_CDSize * 2048) / 1024,
                            infoArray[id].m_ImgID,
                            infoArray[id].m_Flags};
                    }
                }
                qsort(loadedList, loadedCount, sizeof(HeavyModel), CompareHeavyModels);
            }

            auto *files = CAST(tStreamingFileDesc *, ADDR_MS_FILES);
            ImGui::Text("Loaded -> DFF: %d | TXD: %d | COL: %d | IPL: %d | DAT: %d | IFP: %d | RRR: %d | SCM: %d",
                        counts[0], counts[1], counts[2], counts[3], counts[4], counts[5], counts[6], counts[7]);
            qsort(loadedList, loadedCount, sizeof(HeavyModel), CompareHeavyModels);
            if (ImGui::BeginTable("HeavyTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY))
            {
                ImGui::TableSetupColumn("Model ID");
                ImGui::TableSetupColumn("Type");
                ImGui::TableSetupColumn("Size (KB)");
                ImGui::TableSetupColumn("Archive");
                ImGui::TableSetupColumn("Action");
                ImGui::TableHeadersRow();
                size_t limit = loadedCount < 100 ? loadedCount : 100;
                for (size_t i = 0; i < limit; ++i)
                {
                    const HeavyModel &item = loadedList[i];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%d", item.id);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%s", GetModelTypeName(item.id));
                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%u KB", item.sizeKB);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%s", item.imgId < 8 ? files[item.imgId].Name : "N/A");
                    ImGui::TableSetColumnIndex(4);
                    ImGui::PushID(item.id);
                    // Разрешаем удалять только модели без системных/миссионных флагов (0x2 | 0x4 | 0x8)
                    bool isProtected = (item.flags & 0x0E) != 0;
                    if (isProtected)
                    {
                        ImGui::TextDisabled("Locked");
                    }
                    else if (ImGui::SmallButton("Remove") && oRemoveModel)
                    {
                        oRemoveModel(item.id);
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        // --- ВКЛАДКА 3: LIVE LOG ---
        if (ImGui::BeginTabItem("Live Stream Log"))
        {
            ImGui::Checkbox("Pause Log", &g_PauseLog);
            ImGui::SameLine();
            ImGui::Checkbox("Filter Spam", &g_FilterDuplicates);
            if (ImGui::Button("Clear"))
            {
                g_LogMutex.lock();
                g_LogCount = 0;
                g_LogMutex.unlock();
            }
            if (ImGui::BeginChild("LogScroll", ImVec2(0, 0), true))
            {
                g_LogMutex.lock();
                for (size_t i = g_LogCount; i > 0; --i)
                {
                    const StreamLogEntry &entry = g_StreamLogs[i - 1];
                    ImGui::Text("[%u] %-7s | ID: %-5d (%s) | Size: %4zu KB | Flags: 0x%X",
                                entry.timeMs, entry.action, entry.modelId, GetModelTypeName(entry.modelId), entry.sizeKB, entry.flags);
                }
                g_LogMutex.unlock();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// =========================================================
// ХУКИ D3D9 (ENDSCENE & RESET)
// =========================================================
typedef HRESULT(APIENTRY *fnEndScene)(IDirect3DDevice9 *);
fnEndScene oEndScene = nullptr;
HRESULT APIENTRY hkEndScene(IDirect3DDevice9* pDevice) {
    // 1. Переключение меню по F9 или Insert
    static bool keyDown = false;
    bool isPressed = ((GetAsyncKeyState(VK_F9) & 0x8000) != 0) || ((GetAsyncKeyState(VK_INSERT) & 0x8000) != 0);
    if (isPressed && !keyDown) {
        g_ShowInspector = !g_ShowInspector;
    }
    keyDown = isPressed;

    // 2. Однократная инициализация ImGui
    if (!g_ImGuiInit) {
        HWND hWnd = READ_MEM(HWND, ADDR_HWND);
        if (!hWnd) {
            D3DDEVICE_CREATION_PARAMETERS params{};
            if (SUCCEEDED(pDevice->GetCreationParameters(&params))) {
                hWnd = params.hFocusWindow;
            }
        }

        if (hWnd) {
            oWndProc = CAST(WNDPROC, SetWindowLongPtrA(hWnd, GWLP_WNDPROC, CAST(LONG_PTR, hkWndProc)));
            ImGui::CreateContext();

            ImGuiIO& io = ImGui::GetIO();
            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

            ImGui::StyleColorsDark();
            ImGui_ImplWin32_Init(hWnd);
            ImGui_ImplDX9_Init(pDevice);
            g_ImGuiInit = true;
        }
    }

    // 3. Отрисовка кадра и обновление курсора через модуль CursorManager
    if (g_ImGuiInit) {
        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();

        CursorManager::Update(READ_MEM(HWND, ADDR_HWND), g_ShowInspector);

        ImGui::NewFrame();
        RenderInspectorUI();
        ImGui::EndFrame();
        ImGui::Render();
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    }

    return oEndScene(pDevice);
}


typedef HRESULT(APIENTRY *fnReset)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
fnReset oReset = nullptr;
HRESULT APIENTRY hkReset(IDirect3DDevice9 *pDevice, D3DPRESENT_PARAMETERS *pPresentationParameters)
{
    if (g_ImGuiInit)
        ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = oReset(pDevice, pPresentationParameters);
    if (g_ImGuiInit && SUCCEEDED(hr))
        ImGui_ImplDX9_CreateDeviceObjects();
    return hr;
}
// =========================================================
// ТОЧКА ВХОДА
// =========================================================
DWORD WINAPI InitThread(LPVOID)
{
    WriteDebugLog("=== Запуск StreamingInspector ===");

    while (READ_MEM(uintptr_t, ADDR_D3D9_DEVICE) == 0)
    {
        Sleep(100);
    }

    IDirect3DDevice9 *pDevice = READ_MEM(IDirect3DDevice9 *, ADDR_D3D9_DEVICE);
    WriteDebugLog("[INFO] pDevice = 0x%p", pDevice);

    void **vTable = *CAST(void ***, pDevice);
    WriteDebugLog("[INFO] vTable[42] (EndScene) = 0x%p", vTable[42]);

    MH_STATUS mhInit = MH_Initialize();
    WriteDebugLog("[INFO] MH_Initialize = %d", mhInit);

    if (mhInit == MH_OK)
    {
        CursorManager::InitHooks();
        MH_STATUS s1 = MH_CreateHook(vTable[42], CAST(void *, &hkEndScene), CAST(void **, &oEndScene));
        MH_STATUS s2 = MH_CreateHook(vTable[16], CAST(void *, &hkReset), CAST(void **, &oReset));
        WriteDebugLog("[INFO] Hook EndScene = %d, Hook Reset = %d", s1, s2);

        MH_CreateHook(CAST(void *, FUNC_REQUEST_MODEL), CAST(void *, &hkRequestModel), CAST(void **, &oRequestModel));
        MH_CreateHook(CAST(void *, FUNC_CONVERT_BUFFER_TO_OBJ), CAST(void *, &hkConvertBufferToObject), CAST(void **, &oConvertBufferToObject));
        MH_CreateHook(CAST(void *, FUNC_REMOVE_MODEL), CAST(void *, &hkRemoveModel), CAST(void **, &oRemoveModel));

        MH_STATUS sEnable = MH_EnableHook(MH_ALL_HOOKS);
        WriteDebugLog("[INFO] MH_EnableHook = %d", sEnable);
    }
    return 0;
}
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH && lpReserved == nullptr)
    {
        CursorManager::Shutdown();
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        if (g_ImGuiInit)
        {
            ImGui_ImplDX9_Shutdown();
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
        }
    }
    return TRUE;
}