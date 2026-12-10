#include "Logger.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace {
std::mutex g_LogMutex;
FILE* g_LogFile = nullptr;

void WriteLog(const char* level, const char* fmt, va_list args) {
    std::lock_guard<std::mutex> lock(g_LogMutex);

    SYSTEMTIME st{};
    GetLocalTime(&st);

    char msgBuf[1024];
    vsnprintf(msgBuf, sizeof(msgBuf), fmt, args);

    char finalBuf[1280];
    snprintf(finalBuf, sizeof(finalBuf), "[%02d:%02d:%02d.%03d] [%s] %s\n",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level, msgBuf);

    // 1. В окно Output Visual Studio
    OutputDebugStringA(finalBuf);

    // 2. В файл на диске
    if (g_LogFile) {
        std::fputs(finalBuf, g_LogFile);
        std::fflush(g_LogFile);
    }
}
} // namespace

namespace Logger {
void Init(HMODULE hModule, const char* fileName) {
    std::lock_guard<std::mutex> lock(g_LogMutex);
    if (g_LogFile) return;

    char path[MAX_PATH]{};
    GetModuleFileNameA(hModule, path, MAX_PATH);

    // Обрезаем имя .asi до папки плагина
    if (char* lastSlash = std::strrchr(path, '\\')) {
        *(lastSlash + 1) = '\0';
    }

    if (fileName && fileName[0] != '\0') {
        strcat_s(path, fileName);
    } else {
        // Если имя не передано, берем имя .asi с расширением .log
        char modPath[MAX_PATH]{};
        GetModuleFileNameA(hModule, modPath, MAX_PATH);
        if (char* dot = std::strrchr(modPath, '.')) {
            std::strcpy(dot, ".log");
        }
        strcpy_s(path, modPath);
    }

    fopen_s(&g_LogFile, path, "w");
}

void Shutdown() {
    std::lock_guard<std::mutex> lock(g_LogMutex);
    if (g_LogFile) {
        std::fclose(g_LogFile);
        g_LogFile = nullptr;
    }
}

void Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("INFO", fmt, args);
    va_end(args);
}

void Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("WARN", fmt, args);
    va_end(args);
}

void Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("ERROR", fmt, args);
    va_end(args);
}
} // namespace Logger
