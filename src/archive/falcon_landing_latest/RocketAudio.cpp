#define NOMINMAX
#include "RocketAudio.h"
#include "GtaEngine.h"
#include <windows.h>
#include <cmath>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <fstream>

typedef DWORD HSTREAM;
typedef BOOL(WINAPI *tBASS_Init)(int device, DWORD freq, DWORD flags, HWND win, const void *dsguid);
typedef int(WINAPI *tBASS_ErrorGetCode)();
typedef HSTREAM(WINAPI *tBASS_StreamCreateFile)(BOOL mem, const void *file, uint64_t offset, uint64_t length, DWORD flags);
typedef BOOL(WINAPI *tBASS_ChannelPlay)(DWORD handle, BOOL restart);
typedef BOOL(WINAPI *tBASS_ChannelPause)(DWORD handle);
typedef BOOL(WINAPI *tBASS_ChannelSetAttribute)(DWORD handle, DWORD attrib, float value);
typedef BOOL(WINAPI *tBASS_StreamFree)(HSTREAM handle);

#define BASS_SAMPLE_LOOP 4
#define BASS_ATTRIB_FREQ 1
#define BASS_ATTRIB_VOL 2

static tBASS_Init pBASS_Init = nullptr;
static tBASS_ErrorGetCode pBASS_ErrorGetCode = nullptr;
static tBASS_StreamCreateFile pBASS_StreamCreateFile = nullptr;
static tBASS_ChannelPlay pBASS_ChannelPlay = nullptr;
static tBASS_ChannelPause pBASS_ChannelPause = nullptr;
static tBASS_ChannelSetAttribute pBASS_ChannelSetAttribute = nullptr;
static tBASS_StreamFree pBASS_StreamFree = nullptr;
typedef BOOL(WINAPI *tBASS_SetConfig)(DWORD option, DWORD value);
#define BASS_CONFIG_GVOL_STREAM 5

static tBASS_SetConfig pBASS_SetConfig = nullptr;

static HSTREAM g_EngineStream = 0;
static HSTREAM g_BoomStream = 0;
static bool g_AudioReady = false;
static bool g_EnginePlaying = false;
static bool g_BoomTriggeredThisFlight = false;
static std::string g_AudioDebug = "AUDIO: NOT INIT";

static void SetAudioDebug(const char *fmt, ...)
{
    std::vector<char> buf(256, 0);
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf.data(), buf.size(), fmt, args);
    va_end(args);
    g_AudioDebug = buf.data();
}

static bool WriteRocketWavToFile(const char *filepath, float durationSec, bool isSonicBoom)
{
    int sampleRate = 22050;
    int numSamples = (int)(sampleRate * durationSec);
    int dataSize = numSamples * 2;
    std::vector<uint8_t> wav(44 + dataSize, 0);

    auto write32 = [&](int offset, uint32_t val)
    {
        wav.at(offset + 0) = (uint8_t)(val & 0xFF);
        wav.at(offset + 1) = (uint8_t)((val >> 8) & 0xFF);
        wav.at(offset + 2) = (uint8_t)((val >> 16) & 0xFF);
        wav.at(offset + 3) = (uint8_t)((val >> 24) & 0xFF);
    };
    auto write16 = [&](int offset, uint16_t val)
    {
        wav.at(offset + 0) = (uint8_t)(val & 0xFF);
        wav.at(offset + 1) = (uint8_t)((val >> 8) & 0xFF);
    };

    std::memcpy(wav.data() + 0, "RIFF", 4);
    write32(4, 36 + dataSize);
    std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
    write32(16, 16);
    write16(20, 1);
    write16(22, 1);
    write32(24, sampleRate);
    write32(28, sampleRate * 2);
    write16(32, 2);
    write16(34, 16);
    std::memcpy(wav.data() + 36, "data", 4);
    write32(40, dataSize);

    uint32_t seed = isSonicBoom ? 987654321u : 123456789u;
    float brown = 0.0f;
    float lpLow = 0.0f;
    float lpMid = 0.0f;
    float crackle = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        float white = ((float)(seed >> 16) / 32768.0f) - 1.0f;
        float t = (float)i / (float)sampleRate;
        float sample = 0.0f;

        if (!isSonicBoom)
        {
            // 1. Плотная красная зона спектра (40..250 Гц): глубокий коричневый шум + двойной НЧ-фильтр
            brown = (brown + 0.055f * white) * 0.990f;
            lpLow += 0.075f * (brown * 5.2f - lpLow);
            lpMid += 0.24f * (white * 0.45f - lpMid);

            // 2. Вертикальные "иглы" на спектрограмме: острые случайные разрывы ударных волн (Mach crackle)
            float shock = 0.0f;
            if (white > 0.92f)
                shock = (white - 0.92f) * 18.0f;
            else if (white < -0.94f)
                shock = (white + 0.94f) * 14.0f;
            crackle = crackle * 0.72f + shock * 0.28f;

            // 3. Медленное "дыхание" давления факела (5.5 Гц и 13 Гц)
            float wave = 0.78f + 0.22f * std::sin(t * 2.0f * 3.14159f * 5.5f + brown * 2.5f) + 0.12f * std::sin(t * 2.0f * 3.14159f * 13.0f);

            float loopFade = 1.0f;
            if (t < 0.05f)
                loopFade = t / 0.05f;
            else if (t > durationSec - 0.05f)
                loopFade = (durationSec - t) / 0.05f;

            float raw = (lpLow * 1.65f + lpMid * 0.55f) * wave + crackle * 1.15f;
            sample = std::tanh(raw * 1.45f) * 0.78f * loopFade;
        }
        else
        {
            // Мягкий по громкости, но глубокий двойной удар Sonic Boom
            float punch1 = std::exp(-t * 14.0f) * std::sin(t * 2.0f * 3.14159f * 50.0f);
            float t2 = std::max(0.0f, t - 0.14f);
            float punch2 = (t >= 0.14f) ? (std::exp(-t2 * 11.0f) * std::sin(t2 * 2.0f * 3.14159f * 44.0f) * 0.85f) : 0.0f;

            float tailEnv = std::exp(-t * 2.8f);
            brown = (brown + 0.055f * white) * 0.99f;
            float blast = (punch1 + punch2) * 1.1f + brown * 2.8f * tailEnv;

            sample = std::tanh(blast * 1.3f) * 0.65f;
        }

        sample = std::clamp(sample, -0.95f, 0.95f);
        int16_t pcm = (int16_t)(sample * 32767.0f);
        write16(44 + i * 2, (uint16_t)pcm);
    }

    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open())
        return false;
    out.write((const char *)wav.data(), wav.size());
    return out.good();
}

namespace RocketAudio
{

    const char *GetDebugStatus()
    {
        return g_AudioDebug.c_str();
    }

    void Init()
    {
        if (g_AudioReady)
            return;
        HMODULE hBass = GetModuleHandleA("bass.dll");
        if (!hBass)
            hBass = LoadLibraryA("bass.dll");
        if (!hBass)
        {
            SetAudioDebug("AUDIO ERR: bass.dll not found");
            return;
        }

        pBASS_Init = (tBASS_Init)GetProcAddress(hBass, "BASS_Init");
        pBASS_ErrorGetCode = (tBASS_ErrorGetCode)GetProcAddress(hBass, "BASS_ErrorGetCode");
        pBASS_StreamCreateFile = (tBASS_StreamCreateFile)GetProcAddress(hBass, "BASS_StreamCreateFile");
        pBASS_ChannelPlay = (tBASS_ChannelPlay)GetProcAddress(hBass, "BASS_ChannelPlay");
        pBASS_ChannelPause = (tBASS_ChannelPause)GetProcAddress(hBass, "BASS_ChannelPause");
        pBASS_ChannelSetAttribute = (tBASS_ChannelSetAttribute)GetProcAddress(hBass, "BASS_ChannelSetAttribute");
        pBASS_StreamFree = (tBASS_StreamFree)GetProcAddress(hBass, "BASS_StreamFree");

        pBASS_SetConfig = (tBASS_SetConfig)GetProcAddress(hBass, "BASS_SetConfig");
        if (pBASS_SetConfig)
        {
            pBASS_SetConfig(BASS_CONFIG_GVOL_STREAM, 10000);
        }

        if (!pBASS_StreamCreateFile || !pBASS_ChannelPlay || !pBASS_ChannelSetAttribute)
        {
            SetAudioDebug("AUDIO ERR: BASS exports missing");
            return;
        }

        HWND gameHwnd = *(HWND *)0xC97C1C;
        if (pBASS_Init)
        {
            pBASS_Init(-1, 44100, 0, gameHwnd, nullptr);
        }

        std::vector<char> tempDir(MAX_PATH, 0);
        GetTempPathA(MAX_PATH, tempDir.data());

        std::string engTemp = std::string(tempDir.data()) + "falcon9_engine.wav";
        std::string boomTemp = std::string(tempDir.data()) + "falcon9_boom.wav";

        // 1. Двигатель: сначала ищем пользовательский файл в папке игры, иначе генерируем во временный WAV
        g_EngineStream = pBASS_StreamCreateFile(FALSE, "falcon9_engine.ogg", 0, 0, BASS_SAMPLE_LOOP);
        if (!g_EngineStream)
            g_EngineStream = pBASS_StreamCreateFile(FALSE, "falcon9_engine.wav", 0, 0, BASS_SAMPLE_LOOP);
        if (!g_EngineStream)
        {
            WriteRocketWavToFile(engTemp.c_str(), 3.0f, false);
            g_EngineStream = pBASS_StreamCreateFile(FALSE, engTemp.c_str(), 0, 0, BASS_SAMPLE_LOOP);
        }

        if (!g_EngineStream)
        {
            int err = pBASS_ErrorGetCode ? pBASS_ErrorGetCode() : -1;
            SetAudioDebug("AUDIO ERR: StreamCreate failed (code %d)", err);
            return;
        }

        // 2. Звуковой удар (Sonic Boom)
        g_BoomStream = pBASS_StreamCreateFile(FALSE, "falcon9_boom.ogg", 0, 0, 0);
        if (!g_BoomStream)
            g_BoomStream = pBASS_StreamCreateFile(FALSE, "falcon9_boom.wav", 0, 0, 0);
        if (!g_BoomStream)
        {
            WriteRocketWavToFile(boomTemp.c_str(), 1.4f, true);
            g_BoomStream = pBASS_StreamCreateFile(FALSE, boomTemp.c_str(), 0, 0, 0);
        }

        g_AudioReady = true;
        g_EnginePlaying = false;
        SetAudioDebug("AUDIO OK (Handle: 0x%X)", g_EngineStream);
    }

    void Shutdown()
    {
        if (g_EngineStream && pBASS_StreamFree)
        {
            pBASS_StreamFree(g_EngineStream);
            g_EngineStream = 0;
        }
        if (g_BoomStream && pBASS_StreamFree)
        {
            pBASS_StreamFree(g_BoomStream);
            g_BoomStream = 0;
        }
        g_AudioReady = false;
        g_EnginePlaying = false;
    }

    void TriggerSonicBoom(const Vec3 &pos)
    {
        if (!g_AudioReady || !g_BoomStream)
            return;
        Vec3 cam = GtaEngine::GetCameraPosition();
        float dist = (pos - cam).Length();

        float vol = std::clamp((1.0f - dist / 1400.0f) * 0.42f, 0.12f, 0.42f);
        pBASS_ChannelSetAttribute(g_BoomStream, BASS_ATTRIB_VOL, vol);
        pBASS_ChannelPlay(g_BoomStream, TRUE);
    }

    void Update(const Vec3 &rocketPos, const Vec3 &rocketVel, float throttle, float altitudeAGL, bool isActive)
    {
        if (!g_AudioReady)
            Init();
        if (!g_AudioReady || !g_EngineStream)
            return;

        if (altitudeAGL > 360.0f)
        {
            g_BoomTriggeredThisFlight = false;
        }

        if (isActive && !g_BoomTriggeredThisFlight && throttle > 0.30f && altitudeAGL < 270.0f)
        {
            g_BoomTriggeredThisFlight = true;
            TriggerSonicBoom(rocketPos);
        }

        if (!isActive || throttle <= 0.02f)
        {
            if (g_EnginePlaying && pBASS_ChannelPause)
            {
                pBASS_ChannelPause(g_EngineStream);
                g_EnginePlaying = false;
            }
            return;
        }

        Vec3 cam = GtaEngine::GetCameraPosition();
        float dist = (rocketPos - cam).Length();

        float distAtten = 1.0f / (1.0f + (dist / 180.0f) * (dist / 180.0f));
        float groundEcho = (altitudeAGL < 35.0f) ? (1.0f + (35.0f - altitudeAGL) / 35.0f * 0.35f) : 1.0f;

        // Комфортная громкость (не оглушает, максимум 0.38 вплотную к ракете)
        float vol = std::clamp(throttle * distAtten * groundEcho * 0.38f, 0.04f, 0.38f);

        // Глубокий низкий тон Saturn V (от 16.5 кГц на малом газу до 22.5 кГц на полной тяге)
        float freq = 16500.0f + throttle * 6000.0f;

        pBASS_ChannelSetAttribute(g_EngineStream, BASS_ATTRIB_VOL, vol);
        pBASS_ChannelSetAttribute(g_EngineStream, BASS_ATTRIB_FREQ, freq);

        static DWORD lastDebugTick = 0;
        DWORD nowTick = GetTickCount();

        if (!g_EnginePlaying)
        {
            if (!pBASS_ChannelPlay(g_EngineStream, FALSE))
            {
                int err = pBASS_ErrorGetCode ? pBASS_ErrorGetCode() : -1;
                SetAudioDebug("AUDIO PLAY ERR: code %d", err);
                if (err == 5)
                {
                    g_EngineStream = 0;
                    g_BoomStream = 0;
                    g_AudioReady = false;
                }
            }
            else
            {
                g_EnginePlaying = true;
                lastDebugTick = nowTick;
                SetAudioDebug("AUDIO PLAYING | VOL: %.2f | DIST: %.0fm", vol, dist);
            }
        }
        else if (nowTick - lastDebugTick > 150)
        {
            lastDebugTick = nowTick;
            SetAudioDebug("AUDIO PLAYING | VOL: %.2f | DIST: %.0fm", vol, dist);
        }
    }

} // namespace RocketAudio
