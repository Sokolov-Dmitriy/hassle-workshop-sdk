// ─────────────────────────────────────────────────────────────────
//  rh_workshop_sdk.h — SDK воркшопа Hassle, ABI v1 (sdk_abi = 1)
//
//  Автору плагина нужны только этот заголовок и plugin.json.
//  Правила (договор, см. workshop-tz-mvp.md §5):
//   - все строки — UTF-8, NUL-терминированные; память принадлежит
//     вызывающей стороне на время вызова;
//   - колбэки событий (chat/ui/event/settings/position/page/command)
//     зовутся синхронно в потоке игры: в них ЗАПРЕЩЕНЫ сеть, файлы,
//     ожидания. Для работы — task_post / task_timer;
//   - колбэки задач (task_post/task_timer/http_request) зовутся на
//     воркерах хоста, не в потоке игры; колбэк должен быть коротким,
//     длинную работу дробите повторным task_post;
//   - сеть — только через http_request и только на домены из
//     network_allowlist манифеста; свои потоки и своя сеть — стоп-сигнал
//     на ревью;
//   - новые функции добавляются ТОЛЬКО в конец таблицы с ростом
//     sdk_abi; неизвестные коды событий игнорируйте;
//   - при передаче WsHttpRequest / WsSessionInfo обязательно
//     заполняйте поле struct_size = sizeof(...).
// ─────────────────────────────────────────────────────────────────
#ifndef RH_WORKSHOP_SDK_H
#define RH_WORKSHOP_SDK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WS_SDK_ABI 1u

/* Коды возврата функций хоста. */
#define WS_OK              0u
#define WS_ERR_UNSUPPORTED 1u  /* функция в ABI есть, но в этой сборке хоста не реализована */
#define WS_ERR_ARGUMENT    2u
#define WS_ERR_DENIED      3u  /* политика: домен вне network_allowlist и т.п. */
#define WS_ERR_STATE       4u  /* неверное состояние (например, сеть из потока игры) */
#define WS_ERR_BUFFER      5u  /* выходной буфер слишком мал */
#define WS_ERR_NOT_FOUND   6u  /* ключ не найден */

/* Уровни журнала хоста. */
#define WS_LOG_INFO  0
#define WS_LOG_WARN  1
#define WS_LOG_ERROR 2

/* Коды транспортных ошибок HTTP (поле WsHttpResponse.error). */
#define WS_HTTP_OK          0u
#define WS_HTTP_ERR_NETWORK 1u
#define WS_HTTP_ERR_TIMEOUT 2u
#define WS_HTTP_ERR_DENIED  3u
#define WS_HTTP_ERR_ABORTED 4u

/* События жизненного цикла для event_subscribe; коды только пополняются. */
#define WS_EV_UI_READY       1u  /* основная вьюшка cohtml доступна, можно ui_execute */
#define WS_EV_SESSION_START  2u  /* вход завершён (постлогин) */
#define WS_EV_SESSION_END    3u  /* сессия завершена */
#define WS_EV_WINDOW_OPEN    4u  /* payload — имя окна (openInterface) */
#define WS_EV_WINDOW_CLOSE   5u  /* payload — имя окна (interface('X').close или Esc) */
#define WS_EV_PAGE_HIDDEN    6u  /* payload — page_id, страница скрыта хостом */

/* Опции страницы для ui_page_set_options. */
#define WS_PAGE_OPT_NONE        0u
#define WS_PAGE_OPT_INTERACTIVE 1u /* показывать курсор и перехватывать ввод в input/textarea */
#define WS_PAGE_OPT_ESC_CLOSE   2u /* скрывать страницу по Esc (придёт WS_EV_PAGE_HIDDEN) */

/* Модификаторы горячих клавиш для hotkey_register. */
#define WS_MOD_NONE  0u
#define WS_MOD_CTRL  1u
#define WS_MOD_ALT   2u
#define WS_MOD_SHIFT 4u

/* Флаги публикации для author_publish. */
#define WS_IPC_NONE   0u
#define WS_IPC_STICKY 1u /* хост хранит последнее payload в памяти для поздних подписчиков */

/* Типы всплывающих уведомлений для notify_toast / WsNotification.kind. */
#define WS_TOAST_INFO    0u
#define WS_TOAST_SUCCESS 1u
#define WS_TOAST_WARN    2u
#define WS_TOAST_ERROR   3u

/* Стили (размеры) уведомлений для WsNotification.style. */
#define WS_NOTIFY_COMPACT 0u
#define WS_NOTIFY_LARGE   1u

/* Длительность обычных уведомлений (мс) и флаг отсутствия прогресса. */
#define WS_NOTIFY_DURATION_DEFAULT 0u
#define WS_NOTIFY_DURATION_MIN_MS  1500u
#define WS_NOTIFY_DURATION_MAX_MS  10000u
#define WS_NOTIFY_PROGRESS_NONE    (-1)

/* Цели открытия окна Workshop (поле WsWorkshopOpenParams.target). */
#define WS_OPEN_CATALOG   0u /* открыть каталог (все моды) */
#define WS_OPEN_SEARCH    1u /* открыть каталог с заполненным поиском/фильтром */
#define WS_OPEN_MOD       2u /* открыть карточку конкретного мода (mod_id) */
#define WS_OPEN_SETTINGS  3u /* открыть вкладку «Настройки модов» (опц. mod_id) */
#define WS_OPEN_INSTALLED 4u /* открыть вкладку «Установленные» */

/* Слоты замены прицела для crosshair_set / crosshair_clear. */
#define WS_CROSSHAIR_DEFAULT       0u /* основной прицел (.hud-aim-crosshair__crosshair / .hud-aim__container) */
#define WS_CROSSHAIR_KILL          1u /* индикатор убийства (.hud-aim-crosshair_kill) */
#define WS_CROSSHAIR_SNIPER        2u /* прицел снайперской винтовки (.sniper-aim / .hud-aim__sniper) */
#define WS_CROSSHAIR_WEAPON        3u /* прицел для конкретного оружия (weapon_id = "24", "31", ...) */
#define WS_CROSSHAIR_ALL           0xFFFFFFFFu /* снять все прицелы плагина в crosshair_clear */

/* Границы размера прицела (px). */
#define WS_CROSSHAIR_SIZE_DEFAULT  0u
#define WS_CROSSHAIR_SIZE_MIN_PX   16u
#define WS_CROSSHAIR_SIZE_MAX_PX   256u

typedef uint64_t WsHandle;
#define WS_INVALID_HANDLE ((WsHandle)0u)

struct WsHttpResponse;
struct WsHostV1;

typedef void (*ws_chat_cb)(const char* line, void* user_data);
typedef void (*ws_command_cb)(const char* args, void* user_data);
typedef void (*ws_ui_cb)(void* view, const char* script, void* user_data);
typedef void (*ws_event_cb)(uint32_t event, const char* payload, void* user_data);
typedef void (*ws_task_cb)(void* user_data);
typedef void (*ws_http_cb)(const struct WsHttpResponse* resp, void* user_data);
typedef void (*ws_settings_cb)(const char* control_id, double value, void* user_data);
typedef void (*ws_position_cb)(float x, float y, float z, int interior, void* user_data);
typedef void (*ws_page_cb)(const char* page_id, const char* event, const char* payload, void* user_data);
typedef int  (*ws_hotkey_cb)(uint32_t key_code, uint32_t modifiers, void* user_data);
typedef void (*ws_author_msg_cb)(const char* sender_id, const char* topic,
                                 const char* payload, void* user_data);

typedef struct WsHttpRequest {
    uint32_t    struct_size; /* sizeof(WsHttpRequest) */
    uint32_t    timeout_ms;  /* 0 — таймаут по умолчанию хоста */
    const char* method;      /* "GET" или "POST" */
    const char* url;         /* https://<домен из network_allowlist>/... */
    const char* headers;     /* NULL или строки "Name: value" через \r\n */
    const void* body;        /* NULL или тело запроса */
    size_t      body_len;    /* длина тела запроса в байтах */
} WsHttpRequest;

typedef struct WsHttpResponse {
    uint32_t    struct_size; /* sizeof(WsHttpResponse) */
    uint32_t    error;       /* WS_HTTP_OK или WS_HTTP_ERR_* */
    uint32_t    status;      /* HTTP-статус при error == WS_HTTP_OK, иначе 0 */
    uint32_t    reserved;
    const char* headers;     /* NULL или строки заголовков ответа */
    const void* body;        /* NULL или тело ответа (действительно на время колбэка) */
    size_t      body_len;    /* длина тела ответа в байтах */
} WsHttpResponse;

typedef struct WsSessionInfo {
    uint32_t struct_size;    /* sizeof(WsSessionInfo) */
    int32_t  server;         /* номер сервера; 0 — неизвестно */
    char     nickname[64];   /* ник игрока; пусто до входа в сессию */
} WsSessionInfo;

typedef struct WsNotification {
    uint32_t    struct_size; /* sizeof(WsNotification) */
    uint32_t    kind;        /* WS_TOAST_INFO / SUCCESS / WARN / ERROR */
    uint32_t    style;       /* WS_NOTIFY_COMPACT или WS_NOTIFY_LARGE */
    uint32_t    duration_ms; /* 0 — по умолчанию; иначе хост ограничивает в [1500..10000] мс; при progress >= 0 игнорируется */
    int32_t     progress;    /* WS_NOTIFY_PROGRESS_NONE (-1) или 0..100 (требует notifications.progress в plugin.json) */
    const char* tag;         /* NULL или ключ дедупликации/обновления (<= 48 байт); обязателен при progress >= 0 */
    const char* title;       /* заголовок (UTF-8, <= 96 байт) */
    const char* text;        /* текст (UTF-8, <= 320 байт; для COMPACT можно NULL, если задан title) */
    const char* badge;       /* NULL или короткий бейдж/значение справа (COMPACT) / монограмма (LARGE), <= 24 байт */
    const char* facts;       /* NULL или до 3 чипов фактов через '\n' (LARGE, каждый <= 32 байт, всего <= 128 байт) */
} WsNotification;

typedef struct WsWorkshopOpenParams {
    uint32_t    struct_size; /* sizeof(WsWorkshopOpenParams) */
    uint32_t    target;      /* WS_OPEN_* */
    const char* query;       /* строка поиска (UTF-8, <= 64 байт) */
    const char* mod_id;      /* id мода для WS_OPEN_MOD / WS_OPEN_SETTINGS (<= 64 байт) */
    const char* author;      /* опц. фильтр по автору или префиксу id (напр. "rh", <= 64 байт) */
    const char* category;    /* опц. категория ("ui", "transport", "economy", "chat", "utilities") */
} WsWorkshopOpenParams;

typedef struct WsCrosshairSpec {
    uint32_t    struct_size; /* sizeof(WsCrosshairSpec) */
    uint32_t    slot;        /* WS_CROSSHAIR_DEFAULT / KILL / SNIPER / WEAPON */
    uint32_t    size_px;     /* 0 — по умолчанию (48 px); иначе ограничивается в [16..256] px (для SNIPER игнорируется) */
    uint32_t    reserved;    /* должен быть 0 */
    const char* weapon_id;   /* NULL (кроме WS_CROSSHAIR_WEAPON: цифровой ID оружия, напр. "24", "31") */
    const void* png_data;    /* сырые байты PNG (<= 2 МБ, <= 2048x2048) */
    size_t      png_len;     /* размер png_data в байтах (> 0) */
} WsCrosshairSpec;

typedef struct WsHostV1 {
    uint32_t sdk_abi;        /* == WS_SDK_ABI; хост с большим ABI совместим */
    uint32_t struct_size;    /* sizeof(WsHostV1) */
    void*    ctx;            /* непрозрачный контекст плагина (заполняет хост) */

    /* Журнал хоста. level: WS_LOG_INFO / WS_LOG_WARN / WS_LOG_ERROR. */
    void     (*log)(const struct WsHostV1* host, int level, const char* msg);

    /* Путь к личной папке данных плагина (UTF-8). out_len всегда получает требуемую длину (без NUL).
       При недостаточном буфере возвращает WS_ERR_BUFFER. */
    uint32_t (*get_data_dir)(const struct WsHostV1* host, char* out_buf, size_t out_cap, size_t* out_len);

    /* Отмена подписки или таймера по хендлу, полученному из *_subscribe / task_timer. */
    uint32_t (*unsubscribe)(const struct WsHostV1* host, WsHandle handle);

    /* Чат. */
    uint32_t (*chat_subscribe)(const struct WsHostV1* host, ws_chat_cb cb, void* user_data, WsHandle* out_handle);
    uint32_t (*chat_post)(const struct WsHostV1* host, const char* text);        /* локально игроку, на сервер НЕ уходит */

    /* Команды. command_register: name без префикса, игрок вводит /ws_<id>_<name>
       (коллизии исключены). command_register_raw: команда как есть ("/weather");
       если уже занята игрой или другим плагином — WS_ERR_DENIED, конфликт в лог. */
    uint32_t (*command_register)(const struct WsHostV1* host, const char* name, ws_command_cb cb, void* user_data);
    uint32_t (*command_register_raw)(const struct WsHostV1* host, const char* name_with_slash, ws_command_cb cb, void* user_data);
    uint32_t (*send_command)(const struct WsHostV1* host, const char* cmd);      /* на сервер, общая очередь хоста */

    /* UI игры (cohtml). */
    uint32_t (*ui_subscribe)(const struct WsHostV1* host, ws_ui_cb cb, void* user_data, WsHandle* out_handle);
    void     (*ui_execute)(const struct WsHostV1* host, void* view, const char* script);  /* только из колбэка потока игры */

    /* Сессия и жизненный цикл. */
    uint32_t (*session_info)(const struct WsHostV1* host, WsSessionInfo* out);
    uint32_t (*event_subscribe)(const struct WsHostV1* host, uint32_t event, ws_event_cb cb, void* user_data, WsHandle* out_handle);

    /* Фоновые задачи на воркерах хоста. */
    uint32_t (*task_post)(const struct WsHostV1* host, ws_task_cb cb, void* user_data);
    uint32_t (*task_timer)(const struct WsHostV1* host, uint32_t interval_ms, ws_task_cb cb, void* user_data, WsHandle* out_handle);

    /* Сеть через хост (только network_allowlist, только из фонового колбэка). */
    uint32_t (*http_request)(const struct WsHostV1* host, const WsHttpRequest* req, ws_http_cb cb, void* user_data);

    /* Настройки плагина на вкладке «МОДЫ» (рендерит хост, значения хранит автор). */
    uint32_t (*settings_add_button)(const struct WsHostV1* host, const char* control_id, const char* label);
    uint32_t (*settings_add_toggle)(const struct WsHostV1* host, const char* control_id, const char* label, int initial);
    uint32_t (*settings_add_slider)(const struct WsHostV1* host, const char* control_id, const char* label,
                                    int min_v, int max_v, int step, int initial);
    uint32_t (*settings_set)(const struct WsHostV1* host, const char* control_id, double value);
    uint32_t (*settings_on_event)(const struct WsHostV1* host, ws_settings_cb cb, void* user_data);

    /* Позиция игрока: не чаще min_interval_ms и только при смещении >= min_dist (м). */
    uint32_t (*position_subscribe)(const struct WsHostV1* host, uint32_t min_interval_ms, float min_dist,
                                   ws_position_cb cb, void* user_data, WsHandle* out_handle);

    /* Страницы в основном Gameface View. page_id уникален внутри дополнения.
       show/hide/eval применяются на UI-потоке. hide удаляет DOM.
       В eval переменная root указывает на контейнер этой страницы.
       Дополнение выбирает позицию. Для постоянного размещения задайте inline
       CSS (например position:fixed;top:20px;right:24px) в HTML страницы.
       Контейнеры разделяют размещение и события,
       но JS работает в общем документе.
       Строки колбэка действительны до его возврата. */
    uint32_t (*ui_page_register)(const struct WsHostV1* host, const char* page_id, const char* html);
    uint32_t (*ui_page_unregister)(const struct WsHostV1* host, const char* page_id);
    uint32_t (*ui_page_show)(const struct WsHostV1* host, const char* page_id);
    uint32_t (*ui_page_hide)(const struct WsHostV1* host, const char* page_id);
    uint32_t (*ui_page_eval)(const struct WsHostV1* host, const char* page_id, const char* script);
    uint32_t (*ui_page_on_event)(const struct WsHostV1* host, ws_page_cb cb, void* user_data);

    /* Состояние игры и окна. */
    int      (*game_is_focused)(const struct WsHostV1* host);
    int      (*window_is_open)(const struct WsHostV1* host, const char* window_name);

    /* Опции страницы (WS_PAGE_OPT_*) и горячие клавиши (отмена — через unsubscribe). */
    uint32_t (*ui_page_set_options)(const struct WsHostV1* host, const char* page_id, uint32_t flags);
    uint32_t (*hotkey_register)(const struct WsHostV1* host, uint32_t key_code, uint32_t modifiers,
                                ws_hotkey_cb cb, void* user_data, WsHandle* out_handle);

    /* Буфер обмена (разрешено только синхронно внутри ws_page_cb) и клиентские события
       игры (только имена из поля client_events манифеста). */
    uint32_t (*clipboard_read)(const struct WsHostV1* host, char* out_buf, size_t out_cap, size_t* out_len);
    uint32_t (*send_client_event)(const struct WsHostV1* host, const char* event_name, const char* args_json);

    /* Простое key-value хранилище (SharedPreferences в data/<id>/prefs.json).
       Чтение идёт из памяти (безопасно из любого потока); запись обновляет память сразу
       и асинхронно сбрасывается на диск (плюс гарантированный сброс при выгрузке/выходе).
       Не для секретов (без DPAPI) и не для больших баз (до 256 ключей, значение до 8 КБ).
       При отсутствии ключа -> WS_ERR_NOT_FOUND, несовпадении типа -> WS_ERR_STATE;
       prefs_set_str(host, key, NULL) удаляет ключ. */
    uint32_t (*prefs_get_str)(const struct WsHostV1* host, const char* key, char* out_buf, size_t out_cap, size_t* out_len);
    uint32_t (*prefs_set_str)(const struct WsHostV1* host, const char* key, const char* value);
    uint32_t (*prefs_get_num)(const struct WsHostV1* host, const char* key, double* out_val);
    uint32_t (*prefs_set_num)(const struct WsHostV1* host, const char* key, double value);
    uint32_t (*prefs_remove)(const struct WsHostV1* host, const char* key);

    /* Взаимодействие группы плагинов одного автора (префикс id до первой точки):
       - author_get_data_dir: общая папка автора (data/_author/<author>/);
       - author_publish / author_subscribe: изолированная шина сообщений между плагинами
         одного автора; доставка асинхронно на TaskWorker получателя (отправитель своё
         сообщение не получает). При WS_IPC_STICKY последнее значение хранится только в
         памяти хоста; payload == NULL с WS_IPC_STICKY очищает sticky и шлёт "".
         Отписка — через unsubscribe. */
    uint32_t (*author_get_data_dir)(const struct WsHostV1* host, char* out_buf, size_t out_cap, size_t* out_len);
    uint32_t (*author_publish)(const struct WsHostV1* host, const char* topic, const char* payload, uint32_t flags);
    uint32_t (*author_subscribe)(const struct WsHostV1* host, const char* topic,
                                 ws_author_msg_cb cb, void* user_data, WsHandle* out_handle);

    /* Дополнительные утилиты UX и проверки группы:
       - clipboard_write: запись UTF-8 текста в буфер (только синхронно внутри ws_page_cb);
       - notify_toast: единое всплывающее уведомление хоста (kind: WS_TOAST_*);
       - author_is_loaded: 1 если плагин того же автора сейчас активен, иначе 0. */
    uint32_t (*clipboard_write)(const struct WsHostV1* host, const char* text);
    uint32_t (*notify_toast)(const struct WsHostV1* host, const char* title, const char* text, uint32_t kind);
    int      (*author_is_loaded)(const struct WsHostV1* host, const char* plugin_id);

    /* Расширенные уведомления хоста (требуют "notifications" в plugin.json):
       - notify_ex: показ/обновление карточки (compact/large, tag, progress 0..100, badge, facts);
         обычные ограничены <= 10 с; progress >= 0 требует notifications.progress == true, без автотаймера (макс. 1 на мод).
       - notify_dismiss: снятие активного уведомления по tag (NULL — снять все уведомления плагина). */
    uint32_t (*notify_ex)(const struct WsHostV1* host, const WsNotification* notif);
    uint32_t (*notify_dismiss)(const struct WsHostV1* host, const char* tag);

    /* Композиция страниц группы плагинов одного автора (слоты):
       - ui_page_mount: привязывает страницу page_id к слоту <... data-ws-slot="slot_name">
         внутри страницы parent_page_id плагина parent_plugin_id того же автора.
         Пока страница привязана к слоту, ui_page_show монтирует её root внутрь слота
         (когда родительская страница показана и содержит такой слот) вместо document.body;
         события data-ws-action/change приходят в ws_page_cb дочернего плагина напрямую,
         а интерактивность, фокус/курсор, z-index и Esc наследуются от родительской страницы.
         При скрытии, закрытии по Esc, выгрузке или удалении родительской страницы дочерние
         страницы скрываются (приходит WS_EV_PAGE_HIDDEN).
         Возвращает WS_ERR_DENIED при другом авторе или попытке циклического монтирования,
         WS_ERR_NOT_FOUND если родительский плагин или его страница не найдены.
       - ui_page_unmount: отвязывает страницу page_id от слота (идемпотентно -> WS_OK);
         если страница была показана в слоте — скрывает её из DOM до следующего ui_page_show. */
    uint32_t (*ui_page_mount)(const struct WsHostV1* host, const char* page_id,
                              const char* parent_plugin_id, const char* parent_page_id,
                              const char* slot_name);
    uint32_t (*ui_page_unmount)(const struct WsHostV1* host, const char* page_id);

    /* Открытие окна Workshop из плагина (только синхронно по действию пользователя:
       внутри ws_page_cb, ws_command_cb или ws_settings_cb; иначе WS_ERR_DENIED).
       params == NULL открывает каталог (WS_OPEN_CATALOG).
       При вызове из открытой интерактивной страницы плагина хост скрывает её
       и передаёт фокус окну Workshop. Автоустановка не выполняется. */
    uint32_t (*workshop_open)(const struct WsHostV1* host, const WsWorkshopOpenParams* params);

    /* Выделенная замена прицелов (требует "crosshair": true в plugin.json; без ui_execute/ui_modify).
       crosshair_clear(..., WS_CROSSHAIR_ALL, NULL) снимает все прицелы плагина.
       При нескольких активных модах действует последний установивший (после его выгрузки/сброса
       возвращается предыдущий). */
    uint32_t (*crosshair_set)(const struct WsHostV1* host, const WsCrosshairSpec* spec);
    uint32_t (*crosshair_clear)(const struct WsHostV1* host, uint32_t slot, const char* weapon_id);

    /* Выделенная замена иконок HUD и 3D-скинов оружия (требует "weapon_visuals": true в plugin.json).
       weapon_id — цифровой ID оружия ("24", "31", ...); weapon_name — каноническое имя ("desert_eagle", "ak47", ...).
       Передача NULL/"" в *_clear снимает все замены соответствующего типа у плагина. */
    uint32_t (*weapon_icon_set)(const struct WsHostV1* host, const char* weapon_id,
                                const void* png_data, size_t png_len);
    uint32_t (*weapon_icon_clear)(const struct WsHostV1* host, const char* weapon_id);
    uint32_t (*weapon_skin_set)(const struct WsHostV1* host, const char* weapon_name,
                                const void* png_data, size_t png_len);
    uint32_t (*weapon_skin_clear)(const struct WsHostV1* host, const char* weapon_name);

    /* Выделенная локальная замена скина персонажа на время сессии
       (требует "player_skin": true в plugin.json; чисто визуальная,
       не отправляется на сервер, автоматически откатывается при выгрузке/выходе).
       - player_skin_set: установить локальный скин по числовому ID (> 0);
         вызывается только из колбэков игрового потока.
         Коды: WS_OK, WS_ERR_ARGUMENT (<= 0), WS_ERR_NOT_FOUND (ID не найден в базе игры),
         WS_ERR_DENIED (нет "player_skin": true), WS_ERR_STATE (не поток игры / персонаж не в мире /
         UE5 временно отключён после обновления игры).
       - player_skin_reset: вернуть исходный скин персонажа (идемпотентно -> WS_OK;
         вне игрового потока, например в Shutdown, откат ставится в очередь).
       - player_skin_get: получить текущий (out_current_id) и исходный до замены
         (out_original_id, 0 если замена не активна) ID скина. */
    uint32_t (*player_skin_set)(const struct WsHostV1* host, int32_t skin_id);
    uint32_t (*player_skin_reset)(const struct WsHostV1* host);
    uint32_t (*player_skin_get)(const struct WsHostV1* host, int32_t* out_current_id, int32_t* out_original_id);

    /* Выделенная замена 3D-шильдиков (текстур значков) транспорта
       (требует "vehicle_visuals": true в plugin.json; только текстуры
       из /Textures/Vehicles/ или /Textures/VehicleCommon/ с именем,
       содержащим "badge"; автоматический откат при clear/выгрузке/выходе).
       badge_name — имя текстуры UE5 (напр. "badge_bmw_1", "badge_audi_1",
       "shared_truck_badges_1"); NULL/"" в vehicle_badge_clear снимает все
       замены шильдиков этого плагина. */
    uint32_t (*vehicle_badge_set)(const struct WsHostV1* host, const char* badge_name,
                                  const void* png_data, size_t png_len);
    uint32_t (*vehicle_badge_clear)(const struct WsHostV1* host, const char* badge_name);
} WsHostV1;

/* Алиас без номера версии: новые функции добавляются только в конец WsHostV1
   с ростом WS_SDK_ABI; существующие поля и их смещения неизменны. */
typedef WsHostV1 WsHost;

/* Проверка доступности функции в таблице хоста по struct_size и NULL. */
#define WS_HOST_HAS(host, field) \
    ((host) != NULL && \
     (host)->struct_size >= (uint32_t)(offsetof(WsHostV1, field) + sizeof((host)->field)) && \
     (host)->field != NULL)

#ifdef __cplusplus
}
#endif

/* Точка входа плагина (обязательный экспорт):
     extern "C" __declspec(dllexport) uint32_t WorkshopPluginInit(const WsHostV1* host);
   Возврат WS_OK (0) — успех; иначе хост выгружает плагин.

   Необязательный экспорт завершения работы при выгрузке/выходе из игры:
     extern "C" __declspec(dllexport) void WorkshopPluginShutdown(void);

   Примечания по использованию:
   - Во все функции с WsHandle* out_handle можно передавать NULL, если отписка не требуется.
   - На страницах ui_page_register клик по элементу с атрибутом data-ws-action или
     data-ws-event вызывает ws_page_cb(page_id, name, data-ws-payload, user_data).
   - Событие change на input/select/textarea с data-ws-change (или data-ws-action /
     data-ws-event) вызывает ws_page_cb с data-ws-payload (если задан) либо значением el.value. */

#endif /* RH_WORKSHOP_SDK_H */
