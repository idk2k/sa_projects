#pragma once
#include "Memory.h"
#include <d3d9.h>
#include <windows.h>

namespace Game {
    enum class State : int {
        Initial = 0,
        Logo    = 1,
        Menu    = 7,
        Loading = 8,
        Playing = 9
    };

    inline HWND GetWindow() {
        HWND* pHwnd = Mem::Read<HWND*>(0xC17054);
        return pHwnd ? *pHwnd : nullptr;
    }

    inline IDirect3DDevice9* GetD3DDevice() {
        return Mem::Read<IDirect3DDevice9*>(0xC97C28);
    }

    inline bool IsActive() {
        HWND hWnd = GetWindow();
        return hWnd && (Mem::Read<int>(0x8D621C) != 0) && !IsIconic(hWnd);
    }

    inline State GetState() {
        return static_cast<State>(Mem::Read<int>(0xC8D4C0));
    }
}
