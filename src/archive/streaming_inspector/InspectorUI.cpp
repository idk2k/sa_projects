#include "InspectorUI.h"
#include "GameTypes.h"
#include "StreamingCore.h"
#include <Memory.h>
#include <UIManager.h>
#include <algorithm>
#include <cstdio>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <imgui.h>
#include <mutex>

namespace {
struct HeavyModel {
    int32_t id;
    uint32_t sizeKB;
    uint8_t imgId;
    uint8_t flags;
};

void DrawInspectorWindow (bool& isOpen) {
    ImGui::SetNextWindowSize (ImVec2 (720, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin ("GTA SA Streaming Inspector [F9]", &isOpen)) {
        ImGui::End ();
        return;
    }

    // 1. ПАМЯТЬ И ОБЩИЕ ФЛАГИ
    size_t memUsed  = Mem::Read<uint32_t> (ADDR_MS_MEMORY_USED_BYTES);
    size_t memAvail = Mem::Read<size_t> (ADDR_MS_MEMORY_AVAILABLE);
    float memRatio =
    memAvail > 0 ? static_cast<float> (memUsed) / static_cast<float> (memAvail) : 0.0f;

    char overlayBuf[64];
    snprintf (overlayBuf, sizeof (overlayBuf), "%.2f MB / %.2f MB (%.1f%%)",
    memUsed / (1024.0f * 1024.0f), memAvail / (1024.0f * 1024.0f), memRatio * 100.0f);
    ImGui::ProgressBar (memRatio, ImVec2 (-1.0f, 0.0f), overlayBuf);

    ImGui::Text ("Requested: %d | Priority: %u | BigModel: %s | ChannelErr: %d",
    Mem::Read<int32_t> (ADDR_MS_NUM_MODELS_REQ),
    Mem::Read<uint32_t> (ADDR_MS_NUM_PRIORITY_REQ),
    Mem::Read<bool> (ADDR_MS_LOADING_BIG_MODEL) ? "YES" : "NO",
    Mem::Read<int32_t> (ADDR_MS_CHANNEL_ERROR));


    ImGui::Checkbox ("Disable Streaming (ms_disableStreaming)",
    &Mem::Ref<bool> (ADDR_MS_DISABLE_STREAMING));
    ImGui::Separator ();

    // 2. ВКЛАДКИ ИНСПЕКТОРА
    if (ImGui::BeginTabBar ("InspectorTabs")) {
        if (ImGui::BeginTabItem ("Telemetry")) {
            constexpr int count = static_cast<int> (StreamingCore::HISTORY_SIZE);
            int offset = StreamingCore::g_HistoryOffset;

            // Текущие значения (последняя записанная точка)
            int lastIdx     = (offset + count - 1) % count;
            float curMemMB  = StreamingCore::g_MemHistoryMB[lastIdx];
            float curLoadKB = StreamingCore::g_LoadHistoryKB[lastIdx];
            float curUnlKB  = StreamingCore::g_UnloadHistoryKB[lastIdx];
            float maxMemMB =
            static_cast<float> (Mem::Read<size_t> (ADDR_MS_MEMORY_AVAILABLE)) /
            (1024.0f * 1024.0f);

            // 1. График занятой памяти (МБ)
            char memOverlay[64];
            snprintf (memOverlay, sizeof (memOverlay), "Memory: %.1f / %.0f MB",
            curMemMB, maxMemMB);
            ImGui::PlotLines ("##MemPlot", StreamingCore::g_MemHistoryMB, count,
            offset, memOverlay, 0.0f, maxMemMB, ImVec2 (-1.0f, 95.0f));

            ImGui::Spacing ();

            // 2. Гистограмма загрузки моделей (КБ / 250мс)
            char loadOverlay[64];
            snprintf (loadOverlay, sizeof (loadOverlay), "Loaded: %.0f KB / 250ms", curLoadKB);
            ImGui::PushStyleColor (ImGuiCol_PlotHistogram,
            ImVec4 (0.25f, 0.75f, 0.35f, 1.0f)); // Зеленый
            ImGui::PlotHistogram ("##LoadPlot", StreamingCore::g_LoadHistoryKB,
            count, offset, loadOverlay, 0.0f, FLT_MAX, ImVec2 (-1.0f, 85.0f));
            ImGui::PopStyleColor ();

            ImGui::Spacing ();

            // 3. Гистограмма выгрузки моделей (КБ / 250мс)
            char unloadOverlay[64];
            snprintf (unloadOverlay, sizeof (unloadOverlay),
            "Unloaded: %.0f KB / 250ms", curUnlKB);
            ImGui::PushStyleColor (ImGuiCol_PlotHistogram,
            ImVec4 (0.85f, 0.35f, 0.25f, 1.0f)); // Красно-оранжевый
            ImGui::PlotHistogram ("##UnloadPlot", StreamingCore::g_UnloadHistoryKB,
            count, offset, unloadOverlay, 0.0f, FLT_MAX, ImVec2 (-1.0f, 85.0f));
            ImGui::PopStyleColor ();

            ImGui::EndTabItem ();
        }
        if (ImGui::BeginTabItem ("Channels")) {
            auto* channels = reinterpret_cast<tStreamingChannel*> (ADDR_MS_CHANNEL);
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

        if (ImGui::BeginTabItem ("Loaded Models")) {
            static int counts[8] = { 0 };
            static std::vector<HeavyModel> loadedList;
            static uint32_t lastUpdateMs = 0;

            uint32_t now = GetTickCount ();
            if (now - lastUpdateMs > 300) {
                lastUpdateMs = now;
                memset (counts, 0, sizeof (counts));
                loadedList.clear ();
                loadedList.reserve (4096);

                auto* infoArray = reinterpret_cast<CStreamingInfo*> (ADDR_MS_INFO_FOR_MODEL);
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

                        // m_CDSize измеряется в секторах по 2 КБ -> * 2 без риска переполнения
                        loadedList.push_back ({ id, infoArray[id].m_CDSize * 2,
                        infoArray[id].m_ImgID, infoArray[id].m_Flags });
                    }
                }

                // Сортируем ТОЛЬКО топ-100 самых тяжелых моделей вместо всего массива
                size_t topN = std::min<size_t> (100, loadedList.size ());
                std::partial_sort (loadedList.begin (), loadedList.begin () + topN,
                loadedList.end (), [] (const HeavyModel& a, const HeavyModel& b) {
                    return a.sizeKB > b.sizeKB;
                });
            }

            auto* files = reinterpret_cast<tStreamingFileDesc*> (ADDR_MS_FILES);
            ImGui::Text ("Loaded -> DFF: %d | TXD: %d | COL: %d | IPL: %d | "
                         "DAT: %d | IFP: %d | RRR: %d | SCM: %d",
            counts[0], counts[1], counts[2], counts[3], counts[4], counts[5],
            counts[6], counts[7]);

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

                size_t limit = loadedList.size () < 100 ? loadedList.size () : 100;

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

                // Отрисовываем ТОЛЬКО строки, которые реально помещаются в окно
                ImGuiListClipper clipper;
                clipper.Begin (static_cast<int> (StreamingCore::g_LogCount));
                while (clipper.Step ()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        size_t idx = (StreamingCore::g_LogHead + StreamingCore::MAX_LOG_ENTRIES -
                                     1 - static_cast<size_t> (row)) %
                        StreamingCore::MAX_LOG_ENTRIES;
                        const StreamLogEntry& entry = StreamingCore::g_StreamLogs[idx];
                        ImGui::Text ("[%u] %-7s | ID: %-5d (%s) | Size: %4zu "
                                     "KB | Flags: 0x%X",
                        entry.timeMs, entry.action, entry.modelId,
                        GetModelTypeName (entry.modelId), entry.sizeKB, entry.flags);
                    }
                }
            }
            ImGui::EndChild ();
            ImGui::EndTabItem ();
        }
        ImGui::EndTabBar ();
    }
    ImGui::End ();
}
} // namespace

namespace InspectorUI {
void Register () {
    UIManager::SetToggleKey (VK_F9);
    UIManager::RegisterRenderCallback (DrawInspectorWindow);
}
} // namespace InspectorUI
