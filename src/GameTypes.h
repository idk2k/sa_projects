#pragma once
#include <cstdint>
#include <cstddef>
#include <mutex>

#define CAST(T, expr) ((T)(expr))
#define READ_MEM(T, addr) (*((T*)(addr)))
#define REF_MEM(T, addr) (*((T*)(addr)))

// Адреса памяти GTA SA 1.0 US
constexpr uintptr_t ADDR_HWND                 = 0xC97C1C;
constexpr uintptr_t ADDR_D3D9_DEVICE          = 0xC97C28;
constexpr uintptr_t ADDR_MS_MEMORY_AVAILABLE  = 0x8A5A80;
constexpr uintptr_t ADDR_MS_FILES             = 0x8E48D8;
constexpr uintptr_t ADDR_MS_LOADING_BIG_MODEL = 0x8E4A58;
constexpr uintptr_t ADDR_MS_CHANNEL           = 0x8E4A60;
constexpr uintptr_t ADDR_MS_CHANNEL_ERROR     = 0x8E4B90;
constexpr uintptr_t ADDR_MS_NUM_PRIORITY_REQ  = 0x8E4BA0;
constexpr uintptr_t ADDR_MS_MEMORY_USED_BYTES = 0x8E4CB4;
constexpr uintptr_t ADDR_MS_NUM_MODELS_REQ    = 0x8E4CB8;
constexpr uintptr_t ADDR_MS_INFO_FOR_MODEL    = 0x8E4CC0;
constexpr uintptr_t ADDR_MS_DISABLE_STREAMING = 0x9654B0;

// Адреса функций GTA SA 1.0 US
constexpr uintptr_t FUNC_STREAMING_UPDATE          = 0x40E670; // CStreaming::Update()
constexpr uintptr_t FUNC_MAKE_SPACE_FOR            = 0x40E120; // CStreaming::MakeSpaceFor(size_t bytes)
constexpr uintptr_t FUNC_REMOVE_LEAST_USED_MODEL   = 0x40CFD0; // CStreaming::RemoveLeastUsedModel(uint32_t flags)


constexpr uintptr_t FUNC_REQUEST_MODEL         = 0x4087E0;
constexpr uintptr_t FUNC_CONVERT_BUFFER_TO_OBJ = 0x40C6B0;
constexpr uintptr_t FUNC_REMOVE_MODEL          = 0x4089A0;

enum eResourceFirstID : int32_t {
    RESOURCE_ID_DFF               = 0,
    RESOURCE_ID_TXD               = 20000,
    RESOURCE_ID_COL               = 25000,
    RESOURCE_ID_IPL               = 25255,
    RESOURCE_ID_DAT               = 25511,
    RESOURCE_ID_IFP               = 25575,
    RESOURCE_ID_RRR               = 25755,
    RESOURCE_ID_SCM               = 26230,
    RESOURCE_ID_LOADED_LIST_START = 26312,
    RESOURCE_ID_TOTAL             = 26316
};

enum class eChannelState : int32_t {
    IDLE    = 0,
    READING = 1,
    STARTED = 2,
    ERR     = 3
};

enum eStreamingLoadState : uint8_t {
    LOADSTATE_NOT_LOADED = 0,
    LOADSTATE_LOADED     = 1,
    LOADSTATE_REQUESTED  = 2,
    LOADSTATE_READING    = 3,
    LOADSTATE_FINISHING  = 4
};

#pragma pack(push, 1)
struct tStreamingFileDesc {
    char Name[40];
    bool IsNotPlayerImg;
    uint8_t _pad[3];
    uint32_t StreamHandle;
};
static_assert(sizeof(tStreamingFileDesc) == 0x30, "Invalid tStreamingFileDesc size");

struct tStreamingChannel {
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

struct CStreamingInfo {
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

struct StreamLogEntry {
    uint32_t timeMs;
    const char* action;
    int32_t modelId;
    int32_t flags;
    size_t sizeKB;
};

inline const char* GetModelTypeName(int32_t id) {
    if (id < RESOURCE_ID_TXD) return "DFF";
    if (id < RESOURCE_ID_COL) return "TXD";
    if (id < RESOURCE_ID_IPL) return "COL";
    if (id < RESOURCE_ID_DAT) return "IPL";
    if (id < RESOURCE_ID_IFP) return "DAT";
    if (id < RESOURCE_ID_RRR) return "IFP";
    if (id < RESOURCE_ID_SCM) return "RRR";
    if (id < RESOURCE_ID_LOADED_LIST_START) return "SCM";
    return "SYS";
}

inline const char* GetChannelStateName(eChannelState state) {
    switch (state) {
        case eChannelState::IDLE:    return "IDLE";
        case eChannelState::READING: return "READING";
        case eChannelState::STARTED: return "STARTED (Big)";
        case eChannelState::ERR:     return "ERROR";
        default:                     return "UNKNOWN";
    }
}

// Интерфейс доступа к данным стриминга из UI
namespace StreamingCore {
    constexpr size_t MAX_LOG_ENTRIES = 300;
    
    extern std::mutex g_LogMutex;
    extern StreamLogEntry g_StreamLogs[MAX_LOG_ENTRIES];
    extern size_t g_LogCount;
    extern bool g_PauseLog;
    extern bool g_FilterDuplicates;

    // Безопасные запросы на очистку (выполняются в CStreaming::Update)
    void RequestMakeSpace(size_t bytesToFree);
    void RequestCleanAllUnused();
}
