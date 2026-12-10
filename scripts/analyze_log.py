import re
from pathlib import Path

LOG_PATH = Path("d3d9_debug.log")

LINE_RE = re.compile(r"^\[(\d+)\s*\|\s*F:(\d+)\s*\|\s*TID:(\d+)\]\s*(.*)$")


def analyze_log(path: Path):
    if not path.exists():
        print(f"[!] Файл {path} не найден.")
        return

    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    if not lines:
        print("[!] Лог пустой.")
        return

    devices_seen = []
    device_owners = {}
    resets = []
    warnings = []
    draw_frames = 0
    last_frame = 0
    first_ts = None
    last_ts = None
    unclosed_reset = False

    for idx, raw in enumerate(lines, 1):
        m = LINE_RE.match(raw)
        if not m:
            continue

        ts = int(m.group(1))
        frame = int(m.group(2))
        msg = m.group(4)

        if first_ts is None:
            first_ts = ts
        last_ts = ts
        last_frame = max(last_frame, frame)

        # 1. Проверка статусов хуков MinHook
        if "Хуки установлены:" in msg or "Хук CGame::Initialise" in msg:
            for pair in re.findall(r"(\w+(?:\([^)]+\))?)=(\-?\d+)", msg):
                name, code = pair
                if int(code) != 0:
                    warnings.append(f"Строка {idx} (F:{frame}): Ошибка MinHook -> {name}={code}")

        # 2. Фиксация владельца vTable (d3d9.dll / samp.dll / ENB)
        hook_m = re.search(
            r"Переключили хуки на Device=(0x[0-9A-Fa-f]+)\s*\[Reset=([^\s(]+).*?Present=([^\s(]+)",
            msg,
        )
        if hook_m:
            dev_addr, r_mod, p_mod = hook_m.group(1), hook_m.group(2), hook_m.group(3)
            device_owners[dev_addr] = f"Reset:{r_mod}, Present:{p_mod}"
            if not devices_seen or devices_seen[-1][1] != dev_addr:
                devices_seen.append((frame, dev_addr))

        # 3. Смена адреса IDirect3DDevice9 в кадрах
        dev_m = re.search(r"Dev=(0x[0-9A-Fa-f]+)", msg)
        if dev_m:
            dev = dev_m.group(1)
            if not devices_seen or devices_seen[-1][1] != dev:
                devices_seen.append((frame, dev))

        # 4. Контроль парности hkReset ДО / ПОСЛЕ
        if ">>> hkReset ДО:" in msg:
            if unclosed_reset:
                warnings.append(f"Строка {idx} (F:{frame}): Повторный вход в hkReset без завершения предыдущего!")
            unclosed_reset = True
            resets.append({"frame": frame, "before": msg, "after": None})
        elif "<<< hkReset ПОСЛЕ:" in msg:
            unclosed_reset = False
            if resets:
                resets[-1]["after"] = msg
            if "D3D_OK" not in msg:
                warnings.append(f"Строка {idx} (F:{frame}): hkReset завершился с ошибкой -> {msg}")

        # 5. Проверка состояния D3D9 устройства
        if "[ДО ImGui]" in msg or "[ПОСЛЕ ImGui]" in msg:
            if "match=0" in msg:
                warnings.append(f"Строка {idx} (F:{frame}): RenderTarget != BackBuffer (match=0) -> {msg}")
            if "VP=0x0" in msg:
                warnings.append(f"Строка {idx} (F:{frame}): Нулевой Viewport (VP=0x0)")
            cwe_m = re.search(r"CWE=(0x[0-9A-Fa-f]+)", msg)
            if cwe_m and cwe_m.group(1).upper() != "0XF":
                warnings.append(f"Строка {idx} (F:{frame}): Нестандартный ColorWriteEnable={cwe_m.group(1)}")

        # 6. Отрисовка ImGui
        if "[DRAW]" in msg:
            draw_frames += 1
            if "BeginScene=D3D_OK" not in msg or "EndScene=D3D_OK" not in msg:
                warnings.append(f"Строка {idx} (F:{frame}): Ошибка сцены при рендере ImGui -> {msg}")

        # 7. Ошибки CooperativeLevel
        if "CoopLevel изменился:" in msg and "DEVICELOST" in msg:
            warnings.append(f"Строка {idx} (F:{frame}): Потеря устройства -> {msg}")

    if unclosed_reset:
        warnings.append("КРИТИЧНО: Последний вызов hkReset не завершился (краш или зависание внутри oReset)!")

    duration_sec = ((last_ts - first_ts) / 1000.0) if (first_ts is not None and last_ts is not None) else 0.0
    avg_fps = (last_frame / duration_sec) if duration_sec > 0 else 0.0

    print("=== СВОДКА АНАЛИЗА D3D9 ЛОГА ===")
    print(f"Всего строк:        {len(lines)}")
    print(f"Длительность:       {duration_sec:.2f} сек (кадров: {last_frame}, ~{avg_fps:.1f} FPS)")
    print(f"Отрисовано ImGui:   {draw_frames} кадров (в трассировке)")
    print(f"Вызовов Reset:      {len(resets)}")

    print("\n--- Цепочка D3D9 устройств ---")
    for f_num, dev_addr in devices_seen:
        owner_info = f" [{device_owners[dev_addr]}]" if dev_addr in device_owners else ""
        print(f"  Кадр F:{f_num:<6} -> Device = {dev_addr}{owner_info}")

    if resets:
        print("\n--- История Reset ---")
        for r in resets:
            owner = device_owners.get(re.search(r"Dev=(0x[0-9A-Fa-f]+)", r["before"]).group(1), "")
            tag = f" [{owner}]" if owner else ""
            print(f"  [F:{r['frame']}]{tag} {r['before']}")
            if r["after"]:
                print(f"           {r['after']}")

    print("\n--- Диагностика и предупреждения ---")
    if warnings:
        for w in warnings:
            print(f"  [!] {w}")
    else:
        print("  [OK] Аномалий D3D9, ошибок хуков или зависших состояний не обнаружено.")


if __name__ == "__main__":
    analyze_log(LOG_PATH)
