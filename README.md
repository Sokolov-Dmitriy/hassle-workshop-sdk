# Hassle Workshop SDK v1 (`hassle-workshop-sdk`)

Готовый шаблон репозитория и официальный заголовок **SDK v1** для разработки плагинов **Hassle Workshop** (Hassle Online 2.0).

Достаточно нажать **Use this template** на GitHub (или `git clone`) и открыть папку в **CLion / Visual Studio / VS Code** — пресеты из `CMakePresets.json` подхватываются автоматически, зависимости из `deps/deps.json` скачиваются и проверяются по `SHA-256` самим CMake. Ни Python, ни PowerShell не требуются.

## Состав репозитория
- `CMakeLists.txt` + `CMakePresets.json` — чистая сборка x64 MSVC/Ninja + цель `deploy-dev`.
- `config.json` — манифест плагина, политики (`network_allowlist`, `ui_modify`, `ui_replace`, `conflicts`, `send_commands`, `notifications`, `requires`) и секция `build`.
- `include/rh_workshop_sdk.h` — актуальная версия контракта хоста (`WsHostV1` / `WsHost`, сейчас `WS_SDK_ABI = 1`).
- `include/rh_workshop_sdk.hpp` — опциональная header-only C++17 обёртка (`ws::Host`, `ws::Subscription`, `ws::Scope`, `ws::JsEscape`) поверх `rh_workshop_sdk.h` без изменения ABI.
- `v1/rh_workshop_sdk.h` и `v1/rh_workshop_sdk.hpp` — замороженный снимок C ABI v1 и сопутствующая C++17 обёртка. Значение `sdk_abi` в `config.json` определяет минимальную поддерживаемую версию воркшопа и автоматически выбирает `v<N>/` как локально, так и в CI.
- `deps/deps.json` — allowlist сторонних библиотек с `SHA-256` (`nlohmann_json`, `yyjson`, `fmt`, `miniz`, `sqlite3`, `ctre`, `picosha2` и `doctest` для тестов).
- `src/` и `tests/` — минимальный рабочий пример плагина и юнит-тестов.

## Быстрый старт (Windows x64)
1. Настройте свой ID (`author.slug`), название, описание и исходники в `config.json`:
   - `std`: `"c++17"` или `"c++20"`
   - `sources`: массив относительных `.c`/`.cpp` путей внутри репозитория (без `..`)
   - `include_dirs`: относительные пути к заголовкам
   - `deps`: только из allowlist в `deps/deps.json`
   - `win_libs`: по умолчанию `[]` (при необходимости только `bcrypt`, `crypt32`, `shell32`, `ole32`, `version`)
   - `tests`: пути к юнит-тестам без WinAPI (`doctest` подключается автоматически)
   - `embed`: необязательный массив относительных путей к `.html` / `.htm` / `.js` / `.css` файлам для встраивания в плагин (`ws_embedded_assets.hpp`)
2. Соберите плагин и прогоните юнит-тесты из `Developer PowerShell for VS` (или сразу в CLion/VS через пресет `x64-release`):
   ```powershell
   cmake --preset x64-release
   cmake --build --preset release
   ctest --preset release-tests
   ```
3. Скопируйте плагин в dev-папку игры (`%USERPROFILE%\Documents\Hassle Online\Workshop\dev\`):
   ```powershell
   cmake --build --preset deploy-dev
   ```
   При первом добавлении нового мода введите в чате игры `/ws load <id>` (или перезапустите игру), далее для обновления используйте `/ws reload`.

## C++17 обёртка (`rh_workshop_sdk.hpp`)
Если вы пишете на C++17/C++20, вместо ручных `struct_size`, `WS_HOST_HAS`, двойных чтений строк при `WS_ERR_BUFFER` и ручной отписки в `WorkshopPluginShutdown` можно подключить `#include "rh_workshop_sdk.hpp"`:
```cpp
#include "rh_workshop_sdk.hpp"

namespace {
ws::Host g_host;
ws::Scope g_scope;
}

extern "C" __declspec(dllexport) uint32_t WorkshopPluginInit(const WsHostV1* raw) {
    ws::Host host(raw);
    if (!host.check_abi(WS_SDK_ABI)) return WS_ERR_UNSUPPORTED;
    g_host = host;
    g_scope.rearm();

    g_scope += host.command_register("ping", [](std::string_view) {
        if (auto si = g_host.session_info()) {
            g_host.chat_post("Привет, " + std::string(si->nickname));
        }
    });
    return WS_OK;
}

extern "C" __declspec(dllexport) void WorkshopPluginShutdown(void) {
    g_scope.reset();
    g_host = ws::Host{};
}
```
- `ws::Host` не владеет таблицей хоста, проверяет `WS_HOST_HAS`, принимает `std::string_view`, возвращает `std::optional` / `WS_ERR_*` и предоставляет короткие хелперы для настроек (`settings_add_select` / `text` / `keybind` / `color` / `section` / `info`), фильтрованных подписок (`settings_on`, `settings_on_str`, `ui_page_on`), `ui_page_post_message`, `task_post_delayed` и `task_post_main`.
- `ws::Scope` автоматически отписывает все `ws::Subscription` в обратном порядке и отменяет ещё не выполненные `g_scope.task_post(...)` / `g_scope.task_post_delayed(...)` / `g_scope.task_post_main(...)` / `g_scope.http_get(...)` при `reset()`.

## Встраивание `.html` / `.js` / `.css` (`build.embed`)
Чтобы писать UI для Coherent Gameface в отдельных файлах с подсветкой и форматированием (сохраняя поставку одной DLL), перечислите их в `build.embed` в `config.json`:
```json
"build": {
  "embed": ["ui/page.css", "ui/page.html", "ui/page.js"]
}
```
- **Ограничения:** только безопасные относительные пути через `/` (без `..` и `\`), допустимые расширения `.html`, `.htm`, `.js`, `.css`, до 64 файлов, ≤ 512 КБ на файл и ≤ 2 МБ суммарно. Все `.css`/`.html`/`.htm`/`.js` файлы проходят сканер исходников и AI-ревью наравне с C++.
- **Использование в C++:** CMake автоматически генерирует заголовок `ws_embedded_assets.hpp` (доступен и в `plugin`, и в `plugin_tests`). Для пути `ui/page.html` (символы вне `[A-Za-z0-9]` заменяются на `_`, ведущая цифра получает префикс `_`) создаются:
  - `ws_assets::ui_page_html` (`std::string_view`),
  - `ws_assets::ui_page_html_cstr` (`const char*`),
  - поиск по пути: `ws_assets::Get("ui/page.html")` и `ws_assets::GetCStr("ui/page.html")`.
- На этапе генерации снимается UTF-8 BOM, переводы строк нормализуются (`CRLF` → `LF`), а байтовый массив не упирается в лимит 16 КБ на строковый литерал MSVC (`C2026`).

## Правила допуска в каталог
- **Никакой логики автообновления**: запрещено скачивать/заменять `.dll`/`.exe`/`.asi`/`.hmod` или подгружать удалённый JS/HTML (`<script src="http...">`, `fetch`, `XMLHttpRequest`, `eval`). Обновления идут только через Hassle Workshop.
- **Сеть и потоки только через SDK**: `host->http_request` (из `task_post` / `task_post_delayed` / `task_timer`, строго на домены из `network_allowlist`). Периодический `task_timer` (fixed-delay) принимает интервал `>= 1000` мс (до 16 на мод, меньше 1000 — `WS_ERR_ARGUMENT`); для коротких одноразовых задержек и ретраев используйте `task_post_delayed` (`50..86400000` мс, до 32 на мод, отмена через `unsubscribe`), а для вызова main-thread API из воркера (например, `player_skin_set`) — `task_post_main` (до 64 на мод). Свои `std::thread` / `CreateThread`, `WinHTTP` / `WinSock`, хуки WinAPI, `LoadLibrary` / `GetProcAddress` и `.ps1`/`.bat`/бинарные файлы в репозитории запрещены.
- **UI на Gameface**:
  - Не используйте тег `<button>` с кириллицей (используйте `<div data-ws-action="...">`) и CSS `gap`;
  - В шрифте `'Hassle Open Sans'` отсутствуют символы `✓`, `▲`, `▼`, `×`, `•` (рисуются пустыми квадратами) — используйте инлайн-`<svg>` или ASCII (`*`, `-`, `+`);
  - Для `<input>` / `<textarea>` задавайте `font-family: 'Hassle Open Sans', sans-serif` (хост добавляет это правило и по умолчанию для `[data-ws-page]`), а для корректной рамки и вертикального выравнивания текста оборачивайте `<input>` во flex-контейнер; вместо `<select>` используйте переключатели на `<div>`;
  - Режимы страниц (`ui_page_set_options`): `WS_PAGE_OPT_NONE` — неинтерактивный оверлей поверх HUD (`pointer-events: none`), `WS_PAGE_OPT_INTERACTIVE | WS_PAGE_OPT_ESC_CLOSE` — окно с курсором, перехватом клавиатуры и закрытием по `Esc`, `WS_PAGE_OPT_NO_INPUT_FOCUS` — интерактивный оверлей с курсором без перехвата ввода/клавиатуры; `hotkey_register_ex` (`WS_HOTKEY_OPT_ON_RELEASE`) поддерживает события нажатия и отпускания клавиши.
  - Для обмена данными с HTML-страницами без ручного экранирования JS-строк используйте `ui_page_post_message(page_id, event, json_payload)` и `ui_page_subscribe` (с `WsHandle`); в JS на корневом узле доступны `root.wsOn(event, fn)` (возвращает функцию отписки), `root.wsOnMessage(fn)` и `root.wsEmit(event, payload)`.
  - Для меню `/ws mods` доступны расширенные контролы (`settings_add_ex` / `WsSettingSpec`): `Select`, `Text` (включая `PASSWORD`), `Keybind`, `Color`, `Section`, `Info`, подсказки `hint`, `button_text`, `unit`, флаги `DISABLED`/`HIDDEN`, а также многослотовые подписки `settings_subscribe` / `settings_subscribe_str`.
- **Модификация игровых окон и конфликты (`ui_modify`, `ui_replace`, `conflicts` в `config.json`)**:
  - Для вызова `ui_execute` обязательно перечислите редактируемые окна игры в `ui_modify` (мягкие аддитивные правки — несколько модов могут работать на одном окне) или `ui_replace` (полная замена/скрытие штатного экрана — несовместима с другим `ui_replace` на том же окне). При пустых `ui_modify` и `ui_replace` хост отклоняет `ui_execute`, а CI блокирует сборку (`UNDECLARED_UI_MODIFY`). Пересечение одного окна в `ui_modify` и `ui_replace` одного мода запрещено.
  - Известные несовместимости с конкретными версиями других модов можно указать в `"conflicts": ["author.mod <1.2.0"]` (поддерживаются `""`/`"*"`, `=`, `<`, `<=`, `>`, `>=` и составные диапазоны вроде `">=1.0.0 <1.3.0"`).
  - При инъекции в окна игры помечайте добавленные DOM-элементы и `<style>` атрибутом `data-ws-mod="<plugin_id>"` (хост автоматически удалит их при выгрузке/отключении мода), пропускайте чужие узлы `[data-ws-mod]` при обходе DOM, перехватывайте методы через цепочечный `window.__wsHook(target, method, modId, fn)` вместо затирания оригиналов, читайте данные через Vue (`window.interface(...)`) и не используйте `MutationObserver` (вызывает краш Cohtml/V8).
- **Отправка серверных команд (`send_commands` в `config.json`)**:
  - Для вызова `host->send_command(...)` обязательно перечислите разрешённые серверные команды в `"send_commands": ["/sms", ...]` (до 16 команд формата `/cmd`) и укажите `"hud.chat"` в `requires_api`. Хост отклоняет любые команды вне списка (`WS_ERR_DENIED`), а финансовые/системные команды (`/pay`, `/sell*`, `/trade`, `/q`, `/ws`, `/rh*`) запрещены в CI.
- **Уведомления (`notifications` в `config.json`)**:
  - Для показа всплывающих уведомлений (`notify_toast`, `notify_ex`, `notify_dismiss`) укажите `"notifications": true` или `{"enabled": true, "progress": true}` (при отсутствии поля хост возвращает `WS_ERR_DENIED`). У игрока в «Настройки модов» автоматически появляется тумблер отключения уведомлений.
  - Обычные уведомления (`WS_NOTIFY_COMPACT` / `WS_NOTIFY_LARGE`) ограничены длительностью `1500..10000 мс` и не содержат кнопок.
  - Режим прогресса (`progress >= 0` и `tag`) требует явного `"progress": true`, допускается только для конечных фоновых операций (максимум 1 активная карточка на мод, снятие через `notify_dismiss` или `progress == 100`, watchdog 60 с) и проходит отдельную проверку на ревью.
- **Прицелы и визуал оружия (`crosshair`, `weapon_visuals` в `config.json`)**:
  - Чтобы менять прицел или внешний вид оружия без широкого доступа `ui_execute` / `ui_modify`, используйте выделенные ручки SDK (принимают сырые байты валидного PNG):
    - `"crosshair": true` — `crosshair_set` / `crosshair_clear` (`WS_CROSSHAIR_DEFAULT`, `WS_CROSSHAIR_KILL`, `WS_CROSSHAIR_SNIPER`, `WS_CROSSHAIR_WEAPON`, `WS_CROSSHAIR_ALL`; PNG ≤ 2 МБ, ≤ 2048×2048; размер `16..256` px).
    - `"weapon_visuals": true` — `weapon_icon_set` / `weapon_icon_clear` (иконки HUD по цифровому `weapon_id`, PNG ≤ 2 МБ, ≤ 1024×1024) и `weapon_skin_set` / `weapon_skin_clear` (3D-скины оружия по белому списку имён вроде `"desert_eagle"`, `"ak47"`, `"m4"`, PNG ≤ 4 МБ, ≤ 2048×2048).
    - `"ue5.weapon"` (в `requires_api`) — `weapon_get_state` / `weapon_select_slot` (чтение доступных слотов оружия и патронов локального персонажа `EWeaponSlot` `0..11` и переключение активного слота).
    - `"player_skin": true` — `player_skin_set` / `player_skin_reset` / `player_skin_get` (локальная визуальная замена скина персонажа по числовому ID на время сессии без отправки на сервер, с автоматическим откатом при выгрузке).
    - `"vehicle_visuals": true` — `vehicle_badge_set` / `vehicle_badge_clear` (замена 3D-шильдиков транспорта по имени текстуры UE5 вроде `"badge_bmw_1"`, `"badge_audi_1"`, `"shared_truck_badges_1"`, PNG ≤ 2 МБ, ≤ 1024×1024, с автоматическим откатом при сбросе/выгрузке).
  - Без соответствующего права в `config.json` вызов возвращает `WS_ERR_DENIED`. Хост сам разруливает конфликты (последний установивший мод активен; при сбросе или выгрузке возвращается предыдущий).
- **Чистая сборка в CI**: при публикации по тегу `vX.Y.Z` (строгий SemVer, совпадающий с `version` в `config.json`) конвейер игнорирует локальный `CMakeLists.txt` и собирает DLL единым доверенным билдером (`clang-cl` + `/MT` + `xwin`) с официальным `rh_workshop_sdk.h`.
- **Рабочие примеры**: 11 примеров SDK v1 (включая `sample.game-inspector` на все игровые данные и действия; в актуальном заголовке `v1` доступно 81 функция) собраны в репозитории [hassle-workshop-samples](https://github.com/Sokolov-Dmitriy/hassle-workshop-samples).

## Документация и работа с AI-агентами

- Портал разработчиков: https://workshop.hassle.market/docs
- Карта документации для AI (`llms.txt`): https://workshop.hassle.market/llms.txt
- Полная спецификация одним файлом (`llms-full.txt`): https://workshop.hassle.market/llms-full.txt
- Read-only MCP-сервер: `https://workshop.hassle.market/mcp`
- JSON Schema для `config.json`: https://workshop.hassle.market/schemas/config.schema.json

Перед отправкой ветки на сборку запустите локальную проверку манифеста, стоп-правил CI и ограничений Gameface UI:

```powershell
python scripts/check_mod.py
```
