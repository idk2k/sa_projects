#pragma once
#include <d3d9.h>

namespace UIManager {
void InitHooks (IDirect3DDevice9* pDevice);
void Shutdown ();
bool IsVisible ();
} // namespace UIManager
