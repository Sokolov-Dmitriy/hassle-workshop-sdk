// ─────────────────────────────────────────────────────────────────
//  rh_workshop_sdk.h — SDK воркшопа Hassle, ABI v1 (sdk_abi = 1)
//
//  Автору плагина нужны только этот заголовок и config.json.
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
#define WS_PAGE_OPT_NONE           0u
#define WS_PAGE_OPT_INTERACTIVE    1u /* показывать курсор и перехватывать ввод в input/textarea */
#define WS_PAGE_OPT_ESC_CLOSE      2u /* скрывать страницу по Esc (придёт WS_EV_PAGE_HIDDEN) */
#define WS_PAGE_OPT_NO_INPUT_FOCUS 4u /* в паре с INTERACTIVE: показывать курсор, не забирая клавиши движения у игры */

/* Модификаторы горячих клавиш для hotkey_register / hotkey_register_ex. */
#define WS_MOD_NONE  0u
#define WS_MOD_CTRL  1u
#define WS_MOD_ALT   2u
#define WS_MOD_SHIFT 4u

/* Флаги и события для hotkey_register_ex. */
#define WS_HOTKEY_OPT_NONE       0u
#define WS_HOTKEY_OPT_ON_RELEASE 1u /* подавлять автоповтор и слать WS_HOTKEY_EV_UP при отпускании / потере фокуса */
#define WS_HOTKEY_EV_DOWN        1u
#define WS_HOTKEY_EV_UP          2u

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

/* Типы транспорта (WsVehicleState.vehicle_type). */
#define WS_VEH_TYPE_UNKNOWN    0u
#define WS_VEH_TYPE_AUTOMOBILE 1u
#define WS_VEH_TYPE_QUAD       2u
#define WS_VEH_TYPE_HELICOPTER 3u
#define WS_VEH_TYPE_PLANE      4u
#define WS_VEH_TYPE_BOAT       5u
#define WS_VEH_TYPE_TRAIN      6u
#define WS_VEH_TYPE_BIKE       7u
#define WS_VEH_TYPE_BMX        8u
#define WS_VEH_TYPE_TRAILER    9u

/* Причины вызова ws_vehicle_cb для vehicle_subscribe. */
#define WS_VEH_EV_ENTER       1u
#define WS_VEH_EV_EXIT        2u
#define WS_VEH_EV_SEAT_CHANGE 3u
#define WS_VEH_EV_UPDATE      4u
#define WS_VEH_EV_FUEL_UI     5u

/* Типы топлива транспорта (WsVehicleState.fuel_type / vehicle_refuel). */
#define WS_VEH_FUEL_UNKNOWN 0u
#define WS_VEH_FUEL_92      1u
#define WS_VEH_FUEL_95      2u
#define WS_VEH_FUEL_98      3u
#define WS_VEH_FUEL_DT      4u
#define WS_VEH_FUEL_ELECTRO 5u

/* Типы АЗС в окне заправки (WsVehicleState.fuel_station_type). */
#define WS_FUEL_STATION_PETROL  0u
#define WS_FUEL_STATION_ELECTRO 1u

/* Состояния окна АЗС (WsVehicleState.fuel_ui_state). */
#define WS_FUEL_STATE_CLOSED   0u
#define WS_FUEL_STATE_OPEN     1u
#define WS_FUEL_STATE_FILLING  2u
#define WS_FUEL_STATE_FINISHED 3u

/* Действия для vehicle_action (требуют "vehicle_control": true в config.json). */
#define WS_VEH_ACT_TOGGLE_BELT   1u
#define WS_VEH_ACT_TOGGLE_LOCK   2u
#define WS_VEH_ACT_TOGGLE_KEY    3u
#define WS_VEH_ACT_TOGGLE_ENGINE 4u
#define WS_VEH_ACT_TOGGLE_LIGHTS 5u

/* Источники данных в WsVehicleState.source_flags. */
#define WS_VEH_SRC_HUD 1u
#define WS_VEH_SRC_UE5 2u

/* Причины вызова ws_player_cb для player_subscribe. */
#define WS_PLAYER_EV_SESSION 1u /* смена сессии / ника / сервера / player_id / account_id */
#define WS_PLAYER_EV_VITALS  2u /* HP / броня / голод / замерзание / кислород */
#define WS_PLAYER_EV_FINANCE 3u /* наличные / банк / донат / фишки казино */
#define WS_PLAYER_EV_STATUS  4u /* спавн, наручники, прицел, бег, присед, плавание, анимация, скин, уровень, VIP */
#define WS_PLAYER_EV_UPDATE  5u /* прочие обновления (скорость пешком, отыгранные часы, очки кейсов, позиция) */

/* Источники данных в WsPlayerState.source_flags. */
#define WS_PLAYER_SRC_HUD 1u
#define WS_PLAYER_SRC_UE5 2u

/* Битовая маска доступных подсистем хоста (get_capabilities / requires_api / optional_api). */
#define WS_CAP_CORE_HOOKS      (1u << 0) /* "core.hooks"      — Cohtml ExecuteScript и мост событий */
#define WS_CAP_HUD_CHAT        (1u << 1) /* "hud.chat"        — чат и команды */
#define WS_CAP_HUD_UI          (1u << 2) /* "hud.ui"          — ui_page / settings / toast / hotkeys */
#define WS_CAP_HUD_VEHICLE     (1u << 3) /* "hud.vehicle"     — HUD-телеметрия транспорта */
#define WS_CAP_HUD_PLAYER      (1u << 4) /* "hud.player"      — HUD-телеметрия игрока и паспорт */
#define WS_CAP_VEHICLE_CONTROL (1u << 5) /* "vehicle.control" — vehicle_action / vehicle_refuel */
#define WS_CAP_UE5_CORE        (1u << 6) /* "ue5.core"        — UE5 материалы/текстуры (weapon_skin, vehicle_badge) */
#define WS_CAP_UE5_PLAYER_SKIN (1u << 7) /* "ue5.player_skin" — локальная замена скина персонажа */
#define WS_CAP_UE5_VEHICLE     (1u << 8)  /* "ue5.vehicle"     — UE5 телеметрия транспорта */
#define WS_CAP_UE5_PLAYER      (1u << 9)  /* "ue5.player"      — UE5 телеметрия локального игрока */
#define WS_CAP_UE5_WEAPON      (1u << 10) /* "ue5.weapon"      — UE5 слоты оружия и переключение слота */
#define WS_CAP_ALL_KNOWN       ((1u << 11) - 1u)

/* Слоты оружия локального игрока (EWeaponSlot 0..11). */
#define WS_WEAPON_SLOT_COUNT     12u
#define WS_WEAPON_SLOT_FIST      0u
#define WS_WEAPON_SLOT_MELEE     1u
#define WS_WEAPON_SLOT_HANDGUN   2u
#define WS_WEAPON_SLOT_SHOTGUN   3u
#define WS_WEAPON_SLOT_SMG       4u
#define WS_WEAPON_SLOT_RIFLE     5u
#define WS_WEAPON_SLOT_SNIPER    6u
#define WS_WEAPON_SLOT_HEAVY     7u
#define WS_WEAPON_SLOT_THROWN    8u
#define WS_WEAPON_SLOT_SPECIAL   9u
#define WS_WEAPON_SLOT_GIFT      10u
#define WS_WEAPON_SLOT_PARACHUTE 11u

/* Типы контролов настроек плагина (WsSettingSpec.kind). */
#define WS_SETTING_BUTTON  0u
#define WS_SETTING_TOGGLE  1u
#define WS_SETTING_SLIDER  2u
#define WS_SETTING_SELECT  3u /* выпадающий список (options через '\n', значение = индекс 0..N-1) */
#define WS_SETTING_TEXT    4u /* однострочное поле ввода (значение передаётся через settings_on_str_event) */
#define WS_SETTING_KEYBIND 5u /* горячая клавиша (значение = WS_KEYBIND_PACK(vk, modifiers), 0 — сброшено) */
#define WS_SETTING_COLOR   6u /* выбор цвета (значение = 0..0xFFFFFF в settings_on_event и "#RRGGBB" в settings_on_str_event) */
#define WS_SETTING_SECTION 7u /* заголовок секции-разделителя (без значения) */
#define WS_SETTING_INFO    8u /* строка статуса только для чтения (обновляется через settings_set_str) */

/* Флаги контролов настроек (WsSettingSpec.flags / settings_set_flags). */
#define WS_SETTING_FLAG_NONE     0u
#define WS_SETTING_FLAG_DISABLED (1u << 0) /* отображается приглушённым, клики/ввод игнорируются */
#define WS_SETTING_FLAG_HIDDEN   (1u << 1) /* скрыт со страницы настроек */
#define WS_SETTING_FLAG_PASSWORD (1u << 2) /* только для WS_SETTING_TEXT: скрывать ввод точками */

/* Упаковка горячей клавиши для WS_SETTING_KEYBIND. */
#define WS_KEYBIND_NONE           0u
#define WS_KEYBIND_PACK(vk, mods) (((uint32_t)(vk) & 0xFFFFu) | (((uint32_t)(mods) & 0x7u) << 16))
#define WS_KEYBIND_VK(packed)     ((uint32_t)(packed) & 0xFFFFu)
#define WS_KEYBIND_MODS(packed)   (((uint32_t)(packed) >> 16) & 0x7u)

typedef uint64_t WsHandle;
#define WS_INVALID_HANDLE ((WsHandle)0u)

struct WsHttpResponse;
struct WsVehicleState;
struct WsPlayerState;
struct WsWeaponState;
struct WsHostV1;

typedef void (*ws_chat_cb)(const char* line, void* user_data);
typedef void (*ws_command_cb)(const char* args, void* user_data);
typedef void (*ws_ui_cb)(void* view, const char* script, void* user_data);
typedef void (*ws_event_cb)(uint32_t event, const char* payload, void* user_data);
typedef void (*ws_task_cb)(void* user_data);
typedef void (*ws_http_cb)(const struct WsHttpResponse* resp, void* user_data);
typedef void (*ws_settings_cb)(const char* control_id, double value, void* user_data);
typedef void (*ws_settings_str_cb)(const char* control_id, const char* value, void* user_data);
typedef void (*ws_position_cb)(float x, float y, float z, int interior, void* user_data);
typedef void (*ws_page_cb)(const char* page_id, const char* event, const char* payload, void* user_data);
typedef int  (*ws_hotkey_cb)(uint32_t key_code, uint32_t modifiers, void* user_data);
typedef int  (*ws_hotkey_ex_cb)(uint32_t key_code, uint32_t modifiers, uint32_t event, void* user_data);
typedef void (*ws_author_msg_cb)(const char* sender_id, const char* topic,
                                 const char* payload, void* user_data);
typedef void (*ws_vehicle_cb)(uint32_t reason, const struct WsVehicleState* state, void* user_data);
typedef void (*ws_player_cb)(uint32_t reason, const struct WsPlayerState* state, void* user_data);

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
    int32_t     progress;    /* WS_NOTIFY_PROGRESS_NONE (-1) или 0..100 (требует notifications.progress в config.json) */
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

typedef struct WsVehicleState {
    uint32_t struct_size;    /* sizeof(WsVehicleState) */
    uint32_t source_flags;   /* битовая маска WS_VEH_SRC_* */
    uint32_t vehicle_type;   /* WS_VEH_TYPE_* */
    int32_t  vehicle_id;     /* сетевой ID транспорта (0 — неизвестно) */
    uint8_t  in_vehicle;     /* 1 — персонаж в транспорте (водитель или пассажир), 0 — пешком */
    uint8_t  is_driver;      /* 1 — за рулём, 0 — пассажир (или пешком) */
    uint8_t  belt_on;        /* 1 — ремень пристёгнут (при WS_VEH_SRC_HUD) */
    uint8_t  doors_locked;   /* 1 — двери закрыты (при WS_VEH_SRC_HUD) */
    uint8_t  engine_on;      /* 1 — двигатель запущен */
    uint8_t  key_inserted;   /* 1 — ключ в замке зажигания (при WS_VEH_SRC_HUD) */
    uint8_t  lights_on;      /* 1 — фары включены (при WS_VEH_SRC_HUD) */
    uint8_t  is_electro;     /* 1 — электромобиль */
    uint8_t  has_alarm;      /* 1 — обнаружена сигнализация/бесключевой доступ (alarm/door_*) */
    uint8_t  turn_left;      /* 1 — левый поворотник */
    uint8_t  turn_right;     /* 1 — правый поворотник */
    uint8_t  reserved0;      /* 0 */
    float    speed_kmh;      /* текущая скорость (км/ч, из UE5 при наличии) */
    float    max_speed;      /* максимальная скорость спидометра */
    float    fuel;           /* текущий уровень топлива */
    float    max_fuel;       /* ёмкость бака */
    float    mileage;        /* пробег */
    float    damage;         /* повреждение 0..1 */
    float    wash;           /* загрязнение 0..1 */
    float    rpm;            /* обороты двигателя */
    float    max_rpm;        /* максимальные обороты */
    int32_t  gear;              /* текущая передача */
    int32_t  gears_count;       /* всего передач */
    int32_t  model_id;          /* ID модели транспорта (0 — неизвестно) */
    uint32_t fuel_type;         /* рекомендуемое топливо WS_VEH_FUEL_* */
    uint32_t fuel_ui_state;     /* состояние окна АЗС WS_FUEL_STATE_* */
    uint32_t fuel_station_type; /* тип АЗС WS_FUEL_STATION_* */
    float    fuel_ui_tank;      /* текущее топливо/заряд в окне АЗС */
    float    fuel_ui_max_tank;  /* объём бака/заряда в окне АЗС */
    float    fuel_ui_cost;      /* цена за единицу в окне АЗС */
} WsVehicleState;

typedef struct WsPlayerState {
    uint32_t struct_size;      /* sizeof(WsPlayerState) */
    uint32_t source_flags;     /* битовая маска WS_PLAYER_SRC_* */
    int32_t  server;           /* номер сервера (0 — неизвестно) */
    int32_t  player_id;        /* динамический игровой ID на сервере (-1 — неизвестно; 0 валиден) */
    int64_t  account_id;       /* постоянный ID аккаунта / номер паспорта (0 — неизвестно) */
    char     nickname[64];     /* ник игрока (UTF-8, NUL-терминированный) */
    int32_t  skin_id;          /* ID текущего скина (0 — неизвестно) */
    int32_t  level;            /* уровень персонажа (0 — неизвестно) */
    int32_t  passed_hours;     /* отыгранные часы (-1 — неизвестно) */
    int32_t  vip_status;       /* статус VIP (0 — нет / неизвестно) */
    int32_t  case_points;      /* очки кейсов (-1 — неизвестно) */
    int32_t  animation_id;     /* ID текущей анимации из UE5 (0 — нет) */
    int64_t  money;            /* наличные (-1 — неизвестно) */
    int64_t  bank_money;       /* баланс банка (-1 — неизвестно) */
    int64_t  donate;           /* донат-счёт (-1 — неизвестно) */
    int64_t  casino_chips;     /* фишки казино (-1 — неизвестно) */
    float    health;           /* текущее здоровье (-1.0f — неизвестно) */
    float    armour;           /* текущая броня (-1.0f — неизвестно) */
    float    hunger;           /* сытость/голод (-1.0f — неизвестно) */
    float    freeze;           /* замерзание (-1.0f — неизвестно) */
    float    oxygen;           /* кислород (-1.0f — неизвестно) */
    float    move_speed;       /* скорость движения пешком (UE5) */
    float    pos_x;            /* координата X (при has_position == 1) */
    float    pos_y;            /* координата Y (при has_position == 1) */
    float    pos_z;            /* координата Z (при has_position == 1) */
    int32_t  interior;         /* ID интерьера (при has_position == 1) */
    uint8_t  has_position;     /* 1 — pos_x/pos_y/pos_z/interior актуальны */
    uint8_t  is_spawned;       /* 1 — персонаж в мире (UE5 streamed in + PedActor) */
    uint8_t  in_vehicle;       /* 1 — персонаж находится в транспорте */
    uint8_t  is_walking;       /* 1 — идёт шагом (UE5) */
    uint8_t  is_sprinting;     /* 1 — бежит спринтом (UE5) */
    uint8_t  is_crouching;     /* 1 — присел (UE5) */
    uint8_t  is_jumping;       /* 1 — в прыжке (UE5) */
    uint8_t  is_falling;       /* 1 — падает (UE5) */
    uint8_t  is_cuffed;        /* 1 — в наручниках (UE5) */
    uint8_t  is_aiming;        /* 1 — целится (UE5) */
    uint8_t  is_melee_fight;   /* 1 — ближний бой (UE5) */
    uint8_t  is_gun_move;      /* 1 — движение с оружием (UE5) */
    uint8_t  is_swimming;      /* 1 — в воде / плывёт (UE5 SwimState != 0) */
    uint8_t  movement_mode;    /* режим движения UE5 (Anim.MovementMode) */
    uint8_t  lying_position;   /* поза лёжа (Anim.LyingPosition) */
    uint8_t  swim_state;       /* состояние плавания (Anim.SwimState) */
    uint8_t  bicycle_state;    /* состояние на велосипеде (Anim.BicycleState) */
    uint8_t  last_damage_type; /* тип последнего урона (APed.LastDamageType) */
    uint8_t  reserved0[2];     /* 0 */
} WsPlayerState;

typedef struct WsWeaponSlot {
    uint8_t  slot;         /* индекс слота WS_WEAPON_SLOT_* (0..11) */
    uint8_t  present;      /* 1 — предмет/оружие имеется в слоте (для слота 0 всегда 1 при valid == 1) */
    uint16_t weapon_id;    /* ID типа оружия (EWeaponType, соответствует /images/hud/<id>.png) */
    int32_t  ammo_in_clip; /* патроны в магазине (-1 если неизвестно/не огнестрел) */
    int32_t  total_ammo;   /* всего патронов в слоте (-1 если неизвестно) */
    int32_t  clip_size;    /* размер магазина из определения оружия (0 если не огнестрел) */
} WsWeaponSlot;

typedef struct WsWeaponState {
    uint32_t     struct_size;      /* sizeof(WsWeaponState) */
    uint8_t      valid;            /* 1 — локальный персонаж и его WeaponComponent доступны */
    uint8_t      active_slot;      /* текущий активный слот (0..11) */
    uint16_t     active_weapon_id; /* ID активного оружия */
    uint8_t      switch_blocked;   /* 1 — переключение заблокировано игрой (SwitchWeapon.Block / Equip.Block) */
    uint8_t      in_vehicle;       /* 1 — персонаж в транспорте */
    uint8_t      reserved0[2];     /* 0 */
    WsWeaponSlot slots[WS_WEAPON_SLOT_COUNT];
} WsWeaponState;

typedef struct WsSettingSpec {
    uint32_t    struct_size; /* sizeof(WsSettingSpec) */
    uint32_t    kind;        /* WS_SETTING_* */
    uint32_t    flags;       /* WS_SETTING_FLAG_* */
    int32_t     min_v;       /* SLIDER: минимум */
    int32_t     max_v;       /* SLIDER: максимум */
    int32_t     step;        /* SLIDER: шаг (>= 1) */
    uint32_t    max_len;     /* TEXT: макс. длина в байтах (0 -> 128; диапазон 1..256) */
    double      initial_num; /* TOGGLE / SLIDER / SELECT / KEYBIND / COLOR */
    const char* control_id;  /* уникальный ID контрола (<= 64 байт) */
    const char* label;       /* заголовок / подпись (<= 128 байт) */
    const char* hint;        /* NULL или пояснение под заголовком (<= 256 байт) */
    const char* button_text; /* NULL или текст на кнопке BUTTON (<= 32 байт) */
    const char* unit;        /* NULL или единица измерения для SLIDER (<= 16 байт) */
    const char* placeholder; /* NULL или подсказка в пустом поле TEXT (<= 64 байт) */
    const char* initial_str; /* NULL или начальное значение TEXT / INFO / COLOR ("#RRGGBB") */
    const char* options;     /* SELECT: пункты списка через '\n' (1..64, <= 2048 байт) */
} WsSettingSpec;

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
    uint32_t (*send_command)(const struct WsHostV1* host, const char* cmd);      /* на сервер, общая очередь хоста (только команды из поля send_commands манифеста, иначе WS_ERR_DENIED) */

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

    /* Расширенные уведомления хоста (требуют "notifications" в config.json):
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

    /* Выделенная замена прицелов (требует "crosshair": true в config.json; без ui_execute/ui_modify).
       crosshair_clear(..., WS_CROSSHAIR_ALL, NULL) снимает все прицелы плагина.
       При нескольких активных модах действует последний установивший (после его выгрузки/сброса
       возвращается предыдущий). */
    uint32_t (*crosshair_set)(const struct WsHostV1* host, const WsCrosshairSpec* spec);
    uint32_t (*crosshair_clear)(const struct WsHostV1* host, uint32_t slot, const char* weapon_id);

    /* Выделенная замена иконок HUD и 3D-скинов оружия (требует "weapon_visuals": true в config.json).
       weapon_id — цифровой ID оружия ("24", "31", ...); weapon_name — каноническое имя ("desert_eagle", "ak47", ...).
       Передача NULL/"" в *_clear снимает все замены соответствующего типа у плагина. */
    uint32_t (*weapon_icon_set)(const struct WsHostV1* host, const char* weapon_id,
                                const void* png_data, size_t png_len);
    uint32_t (*weapon_icon_clear)(const struct WsHostV1* host, const char* weapon_id);
    uint32_t (*weapon_skin_set)(const struct WsHostV1* host, const char* weapon_name,
                                const void* png_data, size_t png_len);
    uint32_t (*weapon_skin_clear)(const struct WsHostV1* host, const char* weapon_name);

    /* Выделенная локальная замена скина персонажа на время сессии
       (требует "player_skin": true в config.json; чисто визуальная,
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
       (требует "vehicle_visuals": true в config.json; только текстуры
       из /Textures/Vehicles/ или /Textures/VehicleCommon/ с именем,
       содержащим "badge"; автоматический откат при clear/выгрузке/выходе).
       badge_name — имя текстуры UE5 (напр. "badge_bmw_1", "badge_audi_1",
       "shared_truck_badges_1"); NULL/"" в vehicle_badge_clear снимает все
       замены шильдиков этого плагина. */
    uint32_t (*vehicle_badge_set)(const struct WsHostV1* host, const char* badge_name,
                                  const void* png_data, size_t png_len);
    uint32_t (*vehicle_badge_clear)(const struct WsHostV1* host, const char* badge_name);

    /* Состояние транспорта (водитель + пассажир, HUD + UE5) и безопасное управление
       (vehicle_action и vehicle_refuel требуют "vehicle_control": true в config.json).
       - vehicle_get_state: снимок текущего состояния WsVehicleState (out_state->struct_size >= sizeof(WsVehicleState));
       - vehicle_subscribe: подписка на события WS_VEH_EV_* в игровом потоке (отмена — unsubscribe);
       - vehicle_action: выполнить действие WS_VEH_ACT_* для текущего транспорта (в транспорте);
       - vehicle_refuel: выбрать топливо (WS_VEH_FUEL_*, 0 — авто по модели/электро) и запустить
         заправку fill_percent (1..100%) в открытом окне АЗС ('Fuel'). */
    uint32_t (*vehicle_get_state)(const struct WsHostV1* host, WsVehicleState* out_state);
    uint32_t (*vehicle_subscribe)(const struct WsHostV1* host, ws_vehicle_cb cb, void* user_data, WsHandle* out_handle);
    uint32_t (*vehicle_action)(const struct WsHostV1* host, uint32_t action);
    uint32_t (*vehicle_refuel)(const struct WsHostV1* host, uint32_t fuel_type, uint32_t fill_percent);

    /* Состояние локального игрока (сессия, динамический ID на сервере, постоянный ID аккаунта
       из паспорта, финансы, HP/броня/голод, позиция и статусы персонажа из HUD + UE5;
       только чтение данных локального игрока, без спецправ в config.json).
       - player_get_state: снимок текущего состояния WsPlayerState (out_state->struct_size >= sizeof(WsPlayerState));
       - player_subscribe: подписка на события WS_PLAYER_EV_* в игровом потоке (отмена — unsubscribe). */
    uint32_t (*player_get_state)(const struct WsHostV1* host, WsPlayerState* out_state);
    uint32_t (*player_subscribe)(const struct WsHostV1* host, ws_player_cb cb, void* user_data, WsHandle* out_handle);

    /* Возвращает битовую маску WS_CAP_* доступных подсистем хоста на текущей версии игры. */
    uint32_t (*get_capabilities)(const struct WsHostV1* host);

    /* Расширенные контролы и управление настройками вкладки «МОДЫ» (SET-01..05).
       - settings_add_ex: добавить контрол любого типа WS_SETTING_* через WsSettingSpec;
       - settings_set_str: обновить строковое значение (TEXT, INFO, COLOR "#RRGGBB");
       - settings_set_flags: обновить флаги WS_SETTING_FLAG_* (DISABLED / HIDDEN / PASSWORD);
       - settings_on_str_event: обработчик изменений строковых контролов (TEXT, COLOR "#RRGGBB"). */
    uint32_t (*settings_add_ex)(const struct WsHostV1* host, const WsSettingSpec* spec);
    uint32_t (*settings_set_str)(const struct WsHostV1* host, const char* control_id, const char* value);
    uint32_t (*settings_set_flags)(const struct WsHostV1* host, const char* control_id, uint32_t flags);
    uint32_t (*settings_on_str_event)(const struct WsHostV1* host, ws_settings_str_cb cb, void* user_data);

    /* Структурированный канал C++ -> JS для открытой страницы без ручной склейки JS-строк.
       - page_id: зарегистрированная и показанная страница (<= 64 байт); если скрыта или очередь
         (общая с ui_page_eval, макс. 64 операции) заполнена -> WS_ERR_STATE.
       - event: непустое имя события (<= 64 байт, без управляющих символов < 0x20).
       - json_payload: NULL / "" -> JS получает null; иначе строка JSON (<= 65536 байт),
         парсится через JSON.parse (при невалидном JSON передаётся исходной строкой).
       Выполняется на UI-потоке в строгом FIFO-порядке вместе с ui_page_eval.
       На странице у контейнера root (передаётся в ui_page_eval) доступны методы:
         - root.wsOnMessage(function(event, data, root) { ... }) -> функция отписки
         - root.wsOn(eventName, function(data, root) { ... })    -> функция отписки
         - root.wsEmit(eventName, payload)                       -> отправка в ui_page_on_event
           (объекты/числа/boolean сериализуются через JSON.stringify). */
    uint32_t (*ui_page_post_message)(const struct WsHostV1* host,
                                     const char* page_id,
                                     const char* event,
                                     const char* json_payload);

    /* Эргономика рантайма и многослотовые подписки с WsHandle (отмена через unsubscribe):
       - task_post_delayed: одноразовая фоновая задача через delay_ms (50..86400000 мс, до 32 на плагин;
         out_handle опционален, можно отменить через unsubscribe до срабатывания).
       - task_post_main: одноразовая задача на игровом потоке (t_gameThread == true, до 64 на плагин;
         подходит для вызова player_skin_set и др. main-thread API из воркера/HTTP; не для тяжёлых операций).
       - settings_subscribe / settings_subscribe_str: подписки на настройки с WsHandle и опциональным
         фильтром control_id (NULL или "" — все контролы). Работают параллельно со старыми settings_on_*event.
       - ui_page_subscribe: подписка на события страниц с WsHandle и опциональными фильтрами page_id и event
         (NULL или "" — любая страница / любое событие). Внутри колбэка доступны clipboard_read/write и workshop_open. */
    uint32_t (*task_post_delayed)(const struct WsHostV1* host, uint32_t delay_ms,
                                  ws_task_cb cb, void* user_data, WsHandle* out_handle);
    uint32_t (*task_post_main)(const struct WsHostV1* host, ws_task_cb cb, void* user_data);
    uint32_t (*settings_subscribe)(const struct WsHostV1* host, const char* control_id,
                                   ws_settings_cb cb, void* user_data, WsHandle* out_handle);
    uint32_t (*settings_subscribe_str)(const struct WsHostV1* host, const char* control_id,
                                       ws_settings_str_cb cb, void* user_data, WsHandle* out_handle);
    uint32_t (*ui_page_subscribe)(const struct WsHostV1* host, const char* page_id, const char* event,
                                  ws_page_cb cb, void* user_data, WsHandle* out_handle);

    /* Короткий импульс клавиши взаимодействия (Left ALT / KEY_WALK) при фокусе игры и активной сессии. */
    uint32_t (*send_interact_key)(const struct WsHostV1* host);

    /* Расширенная регистрация горячей клавиши (WS_HOTKEY_OPT_*; отмена — через unsubscribe). */
    uint32_t (*hotkey_register_ex)(const struct WsHostV1* host, uint32_t key_code, uint32_t modifiers,
                                   uint32_t flags, ws_hotkey_ex_cb cb, void* user_data, WsHandle* out_handle);

    /* Слоты оружия и предметов в руке локального игрока (UE5 WeaponComponent, только игровой поток,
       требует "ue5.weapon" в requires_api / optional_api).
       - weapon_get_state: снимок слотов 0..11 (out_state->struct_size >= sizeof(WsWeaponState));
       - weapon_select_slot: безопасное переключение активного слота (0..11) при фокусе игры и активной сессии. */
    uint32_t (*weapon_get_state)(const struct WsHostV1* host, WsWeaponState* out_state);
    uint32_t (*weapon_select_slot)(const struct WsHostV1* host, uint32_t slot);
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
