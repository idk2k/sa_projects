#pragma once
#include <cstdint>
#include <cstring>
#include <windows.h>

namespace Mem {
    template <typename T>
    inline T Read(uintptr_t addr) {
        return *reinterpret_cast<const T*>(addr);
    }

    template <typename T>
    inline void Write(uintptr_t addr, const T& value) {
        *reinterpret_cast<T*>(addr) = value;
    }

    template <typename T>
    inline T& Ref(uintptr_t addr) {
        return *reinterpret_cast<T*>(addr);
    }

    // Безопасная запись в защищённую память кода (секции .text / .rdata)
    template <typename T>
    inline void Patch(uintptr_t addr, const T& value) {
        DWORD oldProtect = 0;
        VirtualProtect(reinterpret_cast<void*>(addr), sizeof(T), PAGE_EXECUTE_READWRITE, &oldProtect);
        *reinterpret_cast<T*>(addr) = value;
        VirtualProtect(reinterpret_cast<void*>(addr), sizeof(T), oldProtect, &oldProtect);
    }

    inline void Nop(uintptr_t addr, size_t size) {
        DWORD oldProtect = 0;
        VirtualProtect(reinterpret_cast<void*>(addr), size, PAGE_EXECUTE_READWRITE, &oldProtect);
        std::memset(reinterpret_cast<void*>(addr), 0x90, size);
        VirtualProtect(reinterpret_cast<void*>(addr), size, oldProtect, &oldProtect);
    }

    // Вызов нативных __cdecl функций GTA SA
    template <typename Ret = void, typename... Args>
    inline Ret Call(uintptr_t addr, Args... args) {
        return reinterpret_cast<Ret(__cdecl*)(Args...)>(addr)(args...);
    }

    // Вызов нативных __thiscall методов классов GTA SA
    template <typename Ret = void, typename ClassPtr, typename... Args>
    inline Ret CallMethod(uintptr_t addr, ClassPtr self, Args... args) {
        return reinterpret_cast<Ret(__thiscall*)(ClassPtr, Args...)>(addr)(self, args...);
    }
}
