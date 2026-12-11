#include "StreamingCore.h"
#include "GameTypes.h"
#include <HookManager.h>
#include <Logger.h>
#include <Memory.h>

namespace {

typedef void (__cdecl* fnRequestModel) (int32_t modelId, int32_t flags);
fnRequestModel oRequestModel = nullptr;

typedef bool (__cdecl* fnConvertBufferToObject) (uint8_t* pFileBuffer, int32_t modelId);
fnConvertBufferToObject oConvertBufferToObject = nullptr;

typedef void (__cdecl* fnRemoveModel) (int32_t modelId);
fnRemoveModel oRemoveModel = nullptr;

std::atomic<size_t> g_PendingMakeSpaceBytes{ 0 };
std::atomic<bool> g_PendingCleanAll{ false };

typedef void (__cdecl* fnStreamingUpdate) ();
fnStreamingUpdate oStreamingUpdate = nullptr;

void GameMakeSpaceFor (size_t bytes) {
    Mem::Call (FUNC_MAKE_SPACE_FOR, bytes);
}

bool GameRemoveLeastUsedModel (uint32_t flags) {
    return Mem::Call<bool> (FUNC_REMOVE_LEAST_USED_MODEL, flags);
}

// Указатели на оригинальные функции и ваши detours (перенесенные из main.cpp)
void PushStreamLog (const char* action, int32_t modelId, int32_t flags = 0) {
    if (StreamingCore::g_PauseLog || modelId < 0 || modelId >= RESOURCE_ID_LOADED_LIST_START) {
        return;
    }

    auto* infoArray = reinterpret_cast<CStreamingInfo*> (ADDR_MS_INFO_FOR_MODEL);
    size_t sizeKB = infoArray[modelId].m_CDSize * 2;

    std::lock_guard<std::mutex> lock (StreamingCore::g_LogMutex);

    if (StreamingCore::g_FilterDuplicates && StreamingCore::g_LogCount > 0) {
        size_t checkCount = std::min<size_t> (15, StreamingCore::g_LogCount);
        for (size_t i = 0; i < checkCount; ++i) {
            size_t idx =
            (StreamingCore::g_LogHead + StreamingCore::MAX_LOG_ENTRIES - 1 - i) %
            StreamingCore::MAX_LOG_ENTRIES;
            if (StreamingCore::g_StreamLogs[idx].modelId == modelId &&
            std::strcmp (StreamingCore::g_StreamLogs[idx].action, action) == 0) {
                return;
            }
        }
    }

    // Запись за O(1) без сдвига массива
    StreamingCore::g_StreamLogs[StreamingCore::g_LogHead] = { GetTickCount (),
        action, modelId, flags, sizeKB };
    StreamingCore::g_LogHead = (StreamingCore::g_LogHead + 1) % StreamingCore::MAX_LOG_ENTRIES;

    if (StreamingCore::g_LogCount < StreamingCore::MAX_LOG_ENTRIES) {
        StreamingCore::g_LogCount++;
    }
}


void __cdecl hkStreamingUpdate () {
    // 1. Обработка запроса на освобождение конкретного объема (в байтах)
    size_t bytesToFree = g_PendingMakeSpaceBytes.exchange (0);
    if (bytesToFree > 0) {
        size_t memUsed  = Mem::Read<uint32_t> (ADDR_MS_MEMORY_USED_BYTES);
        size_t memAvail = Mem::Read<size_t> (ADDR_MS_MEMORY_AVAILABLE);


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

    // Обновление графиков каждые 250 мс
    static uint32_t s_LastSampleMs = 0;
    uint32_t now                   = GetTickCount ();
    if (now - s_LastSampleMs >= 250) {
        s_LastSampleMs = now;

        size_t memUsed = Mem::Read<uint32_t> (ADDR_MS_MEMORY_USED_BYTES);
        float usedMB   = static_cast<float> (memUsed) / (1024.0f * 1024.0f);
        float loadedKB = static_cast<float> (
        StreamingCore::g_AccLoadedKB.exchange (0, std::memory_order_relaxed));
        float unloadKB = static_cast<float> (
        StreamingCore::g_AccUnloadedKB.exchange (0, std::memory_order_relaxed));

        int idx                               = StreamingCore::g_HistoryOffset;
        StreamingCore::g_MemHistoryMB[idx]    = usedMB;
        StreamingCore::g_LoadHistoryKB[idx]   = loadedKB;
        StreamingCore::g_UnloadHistoryKB[idx] = unloadKB;

        StreamingCore::g_HistoryOffset =
        (idx + 1) % static_cast<int> (StreamingCore::HISTORY_SIZE);
    }

    oStreamingUpdate ();
}

void __cdecl hkRequestModel (int32_t modelId, int32_t flags) {
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START) {
        auto* infoArray = reinterpret_cast<CStreamingInfo*> (ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState == LOADSTATE_NOT_LOADED) {
            PushStreamLog ("REQUEST", modelId, flags);
        }
    }
    oRequestModel (modelId, flags);
}

bool __cdecl hkConvertBufferToObject (uint8_t* pFileBuffer, int32_t modelId) {
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START) {
        auto* infoArray = reinterpret_cast<CStreamingInfo*> (ADDR_MS_INFO_FOR_MODEL);
        StreamingCore::g_AccLoadedKB.fetch_add (
        infoArray[modelId].m_CDSize * 2, std::memory_order_relaxed);
    }
    PushStreamLog ("CONVERT", modelId);
    return oConvertBufferToObject (pFileBuffer, modelId);
}

void __cdecl hkRemoveModel (int32_t modelId) {
    if (modelId >= 0 && modelId < RESOURCE_ID_LOADED_LIST_START) {
        auto* infoArray = reinterpret_cast<CStreamingInfo*> (ADDR_MS_INFO_FOR_MODEL);
        if (infoArray[modelId].m_LoadState != LOADSTATE_NOT_LOADED) {
            StreamingCore::g_AccUnloadedKB.fetch_add (
            infoArray[modelId].m_CDSize * 2, std::memory_order_relaxed);
            PushStreamLog ("REMOVE", modelId);
        }
    }
    oRemoveModel (modelId);
}

} // namespace


namespace StreamingCore {
void InitHooks () {
    HookManager::Create (FUNC_REQUEST_MODEL, &hkRequestModel, &oRequestModel);
    HookManager::Create (FUNC_CONVERT_BUFFER_TO_OBJ, &hkConvertBufferToObject,
    &oConvertBufferToObject);
    HookManager::Create (FUNC_REMOVE_MODEL, &hkRemoveModel, &oRemoveModel);
    HookManager::Create (FUNC_STREAMING_UPDATE, &hkStreamingUpdate, &oStreamingUpdate);

    Logger::Info ("Хуки стриминга зарегистрированы");
}

void RequestMakeSpace (size_t bytesToFree) {
    g_PendingMakeSpaceBytes.store (bytesToFree);
}

void RequestCleanAllUnused () {
    g_PendingCleanAll.store (true);
}
} // namespace StreamingCore
