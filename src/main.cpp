#include "CursorManager.h"
#include "GameTypes.h"
#include "MinHook.h"
#include "UIManager.h"
#include <cstdio>
#include <cstring>
#include <windows.h>

#pragma comment(lib, "d3d9.lib")

namespace StreamingCore {
std::mutex g_LogMutex;
StreamLogEntry g_StreamLogs[MAX_LOG_ENTRIES];
size_t g_LogCount       = 0;
bool g_PauseLog         = false;
bool g_FilterDuplicates = true;
} // namespace StreamingCore

typedef void (__cdecl* fnRequestModel) (int32_t modelId, int32_t flags);
fnRequestModel oRequestModel = nullptr;

typedef bool (__cdecl* fnConvertBufferToObject) (uint8_t* pFileBuffer, int32_t modelId);
fnConvertBufferToObject oConvertBufferToObject = nullptr;

typedef void (__cdecl* fnRemoveModel) (int32_t modelId);
fnRemoveModel oRemoveModel = nullptr;

#include <atomic>

namespace {
std::atomic<size_t> g_PendingMakeSpaceBytes{ 0 };
std::atomic<bool> g_PendingCleanAll{ false };

typedef void (__cdecl* fnStreamingUpdate) ();
fnStreamingUpdate oStreamingUpdate = nullptr;

typedef void (__cdecl* fnMakeSpaceFor) (size_t bytes);
auto GameMakeSpaceFor = CAST (fnMakeSpaceFor, FUNC_MAKE_SPACE_FOR);

typedef bool (__cdecl* fnRemoveLeastUsedModel) (uint32_t streamingFlags);
auto GameRemoveLeastUsedModel = CAST (fnRemoveLeastUsedModel, FUNC_REMOVE_LEAST_USED_MODEL);
} // namespace

void StreamingCore::RequestMakeSpace (size_t bytesToFree) {
    g_PendingMakeSpaceBytes.store (bytesToFree);
}

void StreamingCore::RequestCleanAllUnused () {
    g_PendingCleanAll.store (true);
}

void __cdecl hkStreamingUpdate () {
    // 1. Обработка запроса на освобождение конкретного объема (в байтах)
    size_t bytesToFree = g_PendingMakeSpaceBytes.exchange (0);
    if (bytesToFree > 0) {
        size_t memUsed  = READ_MEM (uint32_t, ADDR_MS_MEMORY_USED_BYTES);
        size_t memAvail = READ_MEM (size_t, ADDR_MS_MEMORY_AVAILABLE);

        // MakeSpaceFor освобождает память, пока (memAvail - memUsed) не станет >= bytesToFree.
        // Чтобы освободить именно N байт от текущего состояния, передаем требуемый свободный остаток:
        size_t currentFree = (memAvail > memUsed) ? (memAvail - memUsed) : 0;
        GameMakeSpaceFor (currentFree + bytesToFree);
    }

    // 2. Обработка запроса на полную очистку всех неиспользуемых моделей
    if (g_PendingCleanAll.exchange (false)) {
        // Выгружаем по одной самой старой неиспользуемой модели, пока есть что
        // выгружать Флаг 0x0E защищает миссионные и системные ресурсы
        int safetyCounter = 0;
        while (GameRemoveLeastUsedModel (0x0E) && safetyCounter < 5000) {
            safetyCounter++;
        }
    }

    oStreamingUpdate ();
}


void WriteDebugLog (const char* fmt, ...) {
    FILE* f = nullptr;
    fopen_s (&f, "StreamingInspector.log", "a");
    if (f) {
        va_list args;
        va_start (args, fmt);
        vfprintf (f, fmt, args);
        fprintf (f, "\n");
        va_end (args);
        fclose (f);
    }
}

void PushStreamLog (const char* action, int32_t modelId, int32_t flags = 0) {
    if (StreamingCore::g_PauseLog || modelId < 0 || modelId >= RESOURCE_ID_LOADED_LIST_START)
        return;

    auto* infoArray = CAST (CStreamingInfo*, ADDR_MS_INFO_FOR_MODEL);
    size_t sizeKB   = (infoArray[modelId].m_CDSize * 2048) / 1024;

    std::lock_guard<std::mutex> lock (StreamingCore::g_LogMutex);

    if (StreamingCore::g_FilterDuplicates) {
        size_t checkStart =
        StreamingCore::g_LogCount > 15 ? StreamingCore::g_LogCount - 15 : 0;
        for (size_t i = checkStart; i < StreamingCore::g_LogCount; ++i) {
            if (StreamingCore::g_StreamLogs[i].modelId == modelId &&
            strcmp (StreamingCore::g_StreamLogs[i].action, action) == 0) {
                return;
            }
        }
    }

    if (StreamingCore::g_LogCount >= StreamingCore::MAX_LOG_ENTRIES) {
        memmove (&StreamingCore::g_StreamLogs[0], &StreamingCore::g_StreamLogs[1],
        (StreamingCore::MAX_LOG_ENTRIES - 1) * sizeof (StreamLogEntry));
        StreamingCore::g_LogCount = StreamingCore::MAX_LOG_ENTRIES - 1;
    }
    StreamingCore::g_StreamLogs[StreamingCore::g_LogCount++] = { GetTickCount (),
        action, modelId, flags, sizeKB };
}

void __cdecl hkRequestModel (int32_t modelId, int32_t flags) {
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START) {
        auto* infoArray = CAST (CStreamingInfo*, ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState == LOADSTATE_NOT_LOADED) {
            PushStreamLog ("REQUEST", modelId, flags);
        }
    }
    oRequestModel (modelId, flags);
}

bool __cdecl hkConvertBufferToObject (uint8_t* pFileBuffer, int32_t modelId) {
    PushStreamLog ("CONVERT", modelId);
    return oConvertBufferToObject (pFileBuffer, modelId);
}

void __cdecl hkRemoveModel (int32_t modelId) {
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START) {
        auto* infoArray = CAST (CStreamingInfo*, ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState != LOADSTATE_NOT_LOADED) {
            PushStreamLog ("REMOVE", modelId);
        }
    }
    oRemoveModel (modelId);
}
DWORD WINAPI InitThread(LPVOID) {
    WriteDebugLog("=== Запуск StreamingInspector ===");

    while (READ_MEM(uintptr_t, ADDR_D3D9_DEVICE) == 0) {
        Sleep(100);
    }

    // Ждем пока игра выйдет из главного меню в сам игровой процесс (GS_PLAYING_GAME == 9)
    while (READ_MEM(int, 0xC8D4C0) != 9) {
        Sleep(200);
    }
    Sleep(500); // Даем samp.dll завершить инициализацию своего D3D9-прокси

    IDirect3DDevice9* pDevice = READ_MEM(IDirect3DDevice9*, ADDR_D3D9_DEVICE);
    WriteDebugLog("[INFO] pDevice = 0x%p", pDevice);

    MH_STATUS mhInit = MH_Initialize();
    WriteDebugLog("[INFO] MH_Initialize = %d", mhInit);

    if (mhInit == MH_OK) {
        CursorManager::InitHooks();
        UIManager::InitHooks(pDevice);

        MH_CreateHook(CAST(void*, FUNC_REQUEST_MODEL),
                      CAST(void*, &hkRequestModel), CAST(void**, &oRequestModel));
        MH_CreateHook(CAST(void*, FUNC_CONVERT_BUFFER_TO_OBJ),
                      CAST(void*, &hkConvertBufferToObject), CAST(void**, &oConvertBufferToObject));
        MH_CreateHook(CAST(void*, FUNC_REMOVE_MODEL),
                      CAST(void*, &hkRemoveModel), CAST(void**, &oRemoveModel));
        MH_CreateHook(CAST(void*, FUNC_STREAMING_UPDATE),
                      CAST(void*, &hkStreamingUpdate), CAST(void**, &oStreamingUpdate));

        MH_STATUS sEnable = MH_EnableHook(MH_ALL_HOOKS);
        WriteDebugLog("[INFO] MH_EnableHook = %d", sEnable);
    }
    return 0;
}

BOOL APIENTRY DllMain (HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls (hModule);
        CreateThread (nullptr, 0, InitThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        CursorManager::Shutdown ();
        MH_DisableHook (MH_ALL_HOOKS);
        MH_Uninitialize ();
        UIManager::Shutdown ();
    }
    return TRUE;
}