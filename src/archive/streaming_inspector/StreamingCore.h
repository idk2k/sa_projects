#pragma once
#include <cstddef>
#include <cstdint>
#include <mutex>

struct StreamLogEntry {
    uint32_t timeMs;
    const char* action;
    int32_t modelId;
    int32_t flags;
    size_t sizeKB;
};

namespace StreamingCore {
constexpr size_t MAX_LOG_ENTRIES = 300;
constexpr size_t HISTORY_SIZE    = 120;

inline std::mutex g_LogMutex;
inline StreamLogEntry g_StreamLogs[MAX_LOG_ENTRIES]{};
inline size_t g_LogCount       = 0;
inline bool g_PauseLog         = false;
inline bool g_FilterDuplicates = true;
inline size_t g_LogHead        = 0; // Индекс следующей позиции записи

// Данные для графиков (кольцевые буферы)
inline float g_MemHistoryMB[HISTORY_SIZE]{};
inline float g_LoadHistoryKB[HISTORY_SIZE]{};
inline float g_UnloadHistoryKB[HISTORY_SIZE]{};
inline int g_HistoryOffset = 0;

// Счётчики трафика за текущий интервал
inline std::atomic<uint32_t> g_AccLoadedKB{ 0 };
inline std::atomic<uint32_t> g_AccUnloadedKB{ 0 };

void InitHooks ();
void RequestMakeSpace (size_t bytesToFree);
void RequestCleanAllUnused ();
} // namespace StreamingCore
