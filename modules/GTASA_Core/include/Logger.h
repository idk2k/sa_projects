#pragma once
#include <windows.h>

namespace Logger {
    // Инициализация файла лога (по умолчанию создаст файл рядом с вашим .asi)
    void Init(HMODULE hModule, const char* fileName = nullptr);
    void Shutdown();

    void Info(const char* fmt, ...);
    void Warn(const char* fmt, ...);
    void Error(const char* fmt, ...);
}
