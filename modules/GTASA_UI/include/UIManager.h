#pragma once
#include <functional>
#include <windows.h>

namespace UIManager {
    // Тип функции отрисовки интерфейса: принимает ссылку на флаг видимости меню (чтобы можно было закрыть крестиком)
    using RenderCallback = std::function<void(bool& isOpen)>;

    // Инициализация хуков рендера и окна (вызывать в CGame::Initialise или после загрузки)
    void InitHooks();

    // Очистка ресурсов ImGui и StateBlock при выгрузке
    void Shutdown();

    // Регистрация пользовательского окна/виджета (можно вызывать из разных модулей плагина)
    void RegisterRenderCallback(RenderCallback callback);

    // Управление видимостью и горячей клавишей (по умолчанию VK_F9)
    void SetToggleKey(int virtualKey);
    void SetVisible(bool visible);
    bool IsVisible();
}
