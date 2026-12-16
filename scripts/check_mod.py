#!/usr/bin/env python3
"""Локальный pre-flight валидатор модов (C++) и сборок (resource_pack) для Hassle Workshop.

Запуск из корня проекта:
    python scripts/check_mod.py
"""
from __future__ import annotations

import ipaddress
import json
import re
import sys
from pathlib import Path

PLUGIN_ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]{1,30}\.[a-z0-9][a-z0-9-]{1,30}$")
SEMVER_RE = re.compile(r"^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$")
UI_WINDOW_RE = re.compile(r"^[A-Za-z0-9_.-]{1,64}$")
SEND_COMMAND_RE = re.compile(r"^/[a-z][a-z0-9_]{0,31}$")
FORBIDDEN_SEND_COMMAND_RE = re.compile(
    r"^/(?:pay|sell[a-z0-9_]*|transfer|trade|give[a-z0-9_]*|buy[a-z0-9_]*|drop[a-z0-9_]*|bank[a-z0-9_]*|quit|q|report|ask|ws|rh[a-z0-9_]*)$",
    re.IGNORECASE,
)
SAFE_REL_PATH_RE = re.compile(r"^[A-Za-z0-9_./-]+$")
HOSTNAME_RE = re.compile(r"^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?)+$")
SDK_HEADER_REL_RE = re.compile(r"^(?:sdk|include|v[1-9]\d*)/rh_workshop_sdk\.h(?:pp)?$")

VALID_CATEGORIES = {"ui", "transport", "economy", "chat", "utilities"}
VALID_CAPABILITIES = {
    "core.hooks", "hud.chat", "hud.ui", "hud.vehicle", "hud.player",
    "vehicle.control", "ue5.core", "ue5.player_skin", "ue5.vehicle",
    "ue5.player", "ue5.weapon",
}
ALLOWED_DEPS = {"nlohmann_json", "yyjson", "fmt", "miniz", "sqlite3", "ctre", "picosha2"}
ALLOWED_WIN_LIBS = {"bcrypt", "crypt32", "shell32", "ole32", "version"}

FORBIDDEN_EXTS = {
    ".dll", ".exe", ".asi", ".hmod", ".lib", ".a", ".so", ".dylib",
    ".obj", ".o", ".pdb", ".vbs", ".bat", ".cmd", ".ps1", ".scr", ".com", ".msi",
}
SCAN_EXTS = {".c", ".cpp", ".cc", ".cxx", ".h", ".hpp", ".hh", ".hxx", ".inl", ".js", ".html", ".htm", ".css"}
EMBED_EXTS = {".html", ".htm", ".js", ".css"}
UI_EXTS = {".html", ".htm", ".js", ".css"}

SKIP_DIRS = {".git", ".idea", ".vs", ".vscode", ".workshop-deps", "build", "out"}

STOP_RULES: list[tuple[str, str, re.Pattern[str]]] = [
    ("SELF_UPDATE_DOWNLOAD", "URLDownloadToFile запрещён (обновления только через Workshop)", re.compile(r"\bURLDownloadToFile[AW]?\b")),
    ("SELF_UPDATE_URL", "Ссылка на скачивание релиза/бинарника запрещена", re.compile(r"https?://[^\s\"']+(?:/releases/download/|\.(?:dll|exe|asi|hmod)(?:[?\"'\s]|$))", re.IGNORECASE)),
    ("REMOTE_JS_TAG", "Удалённый <script src=...> запрещён", re.compile(r"<script\b[^>]*\bsrc\s*=\s*[\"']?(?:https?:)?//", re.IGNORECASE)),
    ("REMOTE_JS_FETCH", "Сетевые вызовы fetch/XHR/WebSocket в UI запрещены (используйте http_request SDK)", re.compile(r"\b(?:fetch\s*\(|XMLHttpRequest|WebSocket\b)")),
    ("DYNAMIC_JS_EVAL", "Динамический JS (eval / new Function) запрещён", re.compile(r"(?:\beval\s*\(|\bnew\s+Function\s*\()")),
    ("COHTML_MUTATION_OBSERVER", "MutationObserver запрещён в Cohtml (краш V8); используйте window.__wsHook", re.compile(r"\b(?:WebKit)?MutationObserver\b")),
    ("NET_DIRECT_API", "Прямые сетевые WinAPI-вызовы запрещены (используйте host->http_request)", re.compile(r"\b(?:WinHttpOpen|InternetOpen[AW]?|WSAStartup|WSASocket[AW]?|getaddrinfo|gethostbyname)\b")),
    ("THREAD_FORBIDDEN", "Собственные потоки запрещены (используйте host->task_post / task_timer)", re.compile(r"(?:\bstd\s*::\s*(?:thread|jthread|async)\b|\bCreateThread\b|\b_beginthread(?:ex)?\b)")),
    ("INJECT_HOOK", "Хуки/работа с чужой памятью запрещены", re.compile(r"\b(?:SetWindowsHookEx[AW]?|VirtualAlloc(?:Ex)?|VirtualProtect(?:Ex)?|WriteProcessMemory|CreateRemoteThread(?:Ex)?|MH_CreateHook|DetourAttach)\b")),
    ("PROCESS_EXEC", "Запуск внешних процессов запрещён", re.compile(r"\b(?:CreateProcess[AW]?|ShellExecute(?:Ex)?[AW]?|WinExec|_?popen)\b")),
    ("DYN_LOAD_API", "Динамическая загрузка DLL/символов запрещена", re.compile(r"\b(?:LoadLibrary(?:Ex)?[AW]?|GetProcAddress|GetModuleHandle(?:Ex)?[AW]?)\b")),
    ("PRAGMA_COMMENT", "#pragma comment(lib/linker) запрещён (укажите win_libs в config.json)", re.compile(r"#\s*pragma\s+comment\s*\(\s*(?:lib|linker)\b", re.IGNORECASE)),
    ("CLIPBOARD_WINAPI", "Прямой WinAPI буфер обмена запрещён (используйте host->clipboard_read/write)", re.compile(r"\b(?:OpenClipboard|GetClipboardData|SetClipboardData)\b")),
]

GAMEFACE_BUTTON_CYR_RE = re.compile(r"<button\b[^>]*>[^<]*[А-Яа-яЁё]", re.IGNORECASE | re.DOTALL)
GAMEFACE_CSS_BAD_RE = re.compile(r"(?:^|[;{\s])(?:gap|row-gap|column-gap|clip-path)\s*:|display\s*:\s*grid\b|\bclamp\s*\(|margin\s*:\s*auto\b", re.IGNORECASE)
GAMEFACE_GLYPHS_RE = re.compile(r"[✓▲▼×•]")

FORBIDDEN_PACK_CSS_TOKENS = (
    "@import", "@charset", "@namespace",
    "expression(", "behavior:", "-moz-binding",
    "javascript:", "vbscript:", "data:", "http://", "https://", "file://", "//",
    "</style", "<script", "</script",
    "#ws-", "[data-ws-", ".ws-workshop", ".ws-catalog", ".ws-settings", ".ws-toast",
    "#hws-", ".hws-",
)


def is_safe_rel(val: object, allow_exts: set[str] | None = None) -> tuple[bool, str]:
    if not isinstance(val, str) or not val:
        return False, "путь должен быть непустой строкой"
    if val.startswith(("/", "\\")) or re.match(r"^[A-Za-z]:", val) or "\\" in val:
        return False, f"недопустимый путь (только относительный через '/'): {val}"
    if ".." in Path(val).parts or not SAFE_REL_PATH_RE.match(val):
        return False, f"небезопасный путь: {val}"
    if allow_exts is not None and Path(val).suffix.lower() not in allow_exts:
        return False, f"недопустимое расширение файла: {val}"
    return True, ""


def is_public_host(host: str) -> bool:
    if not isinstance(host, str):
        return False
    h = host.strip().lower()
    if not h or "*" in h or "/" in h or ":" in h or h == "localhost" or h.endswith((".localhost", ".local", ".internal")):
        return False
    try:
        ipaddress.ip_address(h)
        return False
    except ValueError:
        pass
    return bool(HOSTNAME_RE.match(h))


def check_resource_pack(root: Path, data: dict, errors: list[str], warnings: list[str]) -> None:
    assets = data.get("assets")
    if not isinstance(assets, dict):
        errors.append("config.json: [PACK_ASSETS] для kind='resource_pack' требуется объект assets")
        return
    theme_css = assets.get("theme_css")
    ui_files = assets.get("ui_files")
    if not theme_css and not ui_files:
        errors.append("config.json: [PACK_ASSETS] укажите assets.theme_css, непустой assets.ui_files или оба поля")
    if theme_css is not None:
        ok, msg = is_safe_rel(theme_css, {".css"})
        if not ok or not str(theme_css).startswith("assets/"):
            errors.append(f"config.json: [PACK_THEME_CSS] theme_css должен лежать в assets/*.css ({msg})")
        else:
            p = root / str(theme_css)
            if not p.is_file():
                errors.append(f"config.json: [PACK_THEME_MISSING] файл не найден: {theme_css}")
            elif p.stat().st_size > 1024 * 1024:
                errors.append(f"{theme_css}: [PACK_CSS_SIZE] превышает 1 МБ")
            else:
                css_text = p.read_text(encoding="utf-8", errors="replace").lower()
                for tok in FORBIDDEN_PACK_CSS_TOKENS:
                    if tok in css_text:
                        errors.append(f"{theme_css}: [PACK_CSS_FORBIDDEN] запрещённый токен '{tok}'")
    if ui_files is not None:
        if not isinstance(ui_files, dict) or not ui_files:
            errors.append("config.json: [PACK_UI_FILES] ui_files должен быть непустым объектом")
        else:
            allowed_ext = {".png", ".jpg", ".jpeg", ".webp", ".svg", ".ttf", ".otf", ".woff", ".woff2", ".mp3", ".ogg", ".wav"}
            for target_key, src_rel in ui_files.items():
                if not isinstance(target_key, str) or target_key.lower().startswith("main/sounds/car/") or target_key.lower().startswith("sounds/car/"):
                    errors.append(f"config.json: [PACK_UI_TARGET] запрещённый целевой путь: {target_key!r}")
                if Path(str(target_key)).suffix.lower() not in allowed_ext:
                    errors.append(f"config.json: [PACK_UI_EXT] запрещённое расширение цели: {target_key!r}")
                ok, msg = is_safe_rel(src_rel, allowed_ext)
                if not ok or not str(src_rel).startswith("assets/"):
                    errors.append(f"config.json: [PACK_UI_SRC] неверный путь источника '{src_rel}': {msg}")
                elif not (root / str(src_rel)).is_file():
                    errors.append(f"config.json: [PACK_UI_MISSING] файл не найден: {src_rel}")


def check_mod(root: Path, data: dict, errors: list[str], warnings: list[str]) -> None:
    if data.get("sdk_abi") != 1:
        errors.append(f"config.json: [MANIFEST_ABI] ожидается sdk_abi: 1, получено {data.get('sdk_abi')!r}")

    for field in ("requires_api", "optional_api"):
        vals = data.get(field)
        if vals is not None:
            if not isinstance(vals, list):
                errors.append(f"config.json: [{field.upper()}] должен быть массивом")
            else:
                for cap in vals:
                    if cap not in VALID_CAPABILITIES:
                        errors.append(f"config.json: [{field.upper()}] неизвестная capability: {cap!r}")

    ui_mod = set(map(str.lower, data.get("ui_modify") or [])) if isinstance(data.get("ui_modify"), list) else set()
    ui_rep = set(map(str.lower, data.get("ui_replace") or [])) if isinstance(data.get("ui_replace"), list) else set()
    for ov in sorted(ui_mod & ui_rep):
        errors.append(f"config.json: [MANIFEST_UI_OVERLAP] окно '{ov}' указано одновременно в ui_modify и ui_replace")

    net = data.get("network_allowlist")
    if isinstance(net, list):
        if len(net) > 32:
            errors.append("config.json: [MANIFEST_NET] более 32 доменов в network_allowlist")
        for host in net:
            if not is_public_host(str(host)):
                errors.append(f"config.json: [MANIFEST_NET] недопустимый домен: {host!r}")

    cmds = data.get("send_commands")
    if isinstance(cmds, list):
        if len(cmds) > 16:
            errors.append("config.json: [MANIFEST_SEND_COMMANDS] более 16 команд")
        for cmd in cmds:
            c = str(cmd).strip().lower()
            if not SEND_COMMAND_RE.match(c):
                errors.append(f"config.json: [MANIFEST_SEND_COMMANDS] неверный формат команды: {cmd!r}")
            elif FORBIDDEN_SEND_COMMAND_RE.match(c):
                errors.append(f"config.json: [MANIFEST_SEND_COMMANDS_FORBIDDEN] запрещённая команда: {c}")

    build = data.get("build")
    if not isinstance(build, dict):
        errors.append("config.json: [MANIFEST_BUILD] отсутствует секция build")
        return

    if build.get("std", "c++17") not in ("c++17", "c++20"):
        errors.append(f"config.json: [BUILD_STD] неподдерживаемый стандарт: {build.get('std')!r}")

    sources = build.get("sources")
    if not isinstance(sources, list) or not sources:
        errors.append("config.json: [BUILD_SOURCES] build.sources должен быть непустым массивом")
    else:
        for s in sources:
            ok, msg = is_safe_rel(s, {".c", ".cpp", ".cc", ".cxx"})
            if not ok:
                errors.append(f"config.json: [BUILD_PATH] {msg}")
            elif not (root / str(s)).is_file():
                errors.append(f"config.json: [BUILD_SRC_MISSING] исходник не найден: {s}")

    for inc in build.get("include_dirs") or []:
        ok, msg = is_safe_rel(inc)
        if not ok:
            errors.append(f"config.json: [BUILD_INC] {msg}")
        elif not (root / str(inc)).is_dir():
            errors.append(f"config.json: [BUILD_INC_MISSING] папка не найдена: {inc}")

    for dep in build.get("deps") or []:
        if dep not in ALLOWED_DEPS:
            errors.append(f"config.json: [BUILD_DEP_FORBIDDEN] библиотека '{dep}' не входит в deps/deps.json")

    for lib in build.get("win_libs") or []:
        if str(lib).lower() not in ALLOWED_WIN_LIBS:
            errors.append(f"config.json: [BUILD_WINLIB_FORBIDDEN] библиотека '{lib}' не разрешена")

    embed = build.get("embed") or []
    if len(embed) > 64:
        errors.append("config.json: [BUILD_EMBED_LIMIT] более 64 файлов в build.embed")
    total_embed = 0
    for e in embed:
        ok, msg = is_safe_rel(e, EMBED_EXTS)
        if not ok:
            errors.append(f"config.json: [BUILD_EMBED] {msg}")
        elif not (root / str(e)).is_file():
            errors.append(f"config.json: [BUILD_EMBED_MISSING] файл не найден: {e}")
        else:
            sz = (root / str(e)).stat().st_size
            total_embed += sz
            if sz > 512 * 1024:
                errors.append(f"{e}: [BUILD_EMBED_SIZE] файл больше 512 КБ")
    if total_embed > 2 * 1024 * 1024:
        errors.append("config.json: [BUILD_EMBED_TOTAL] суммарный размер build.embed превысил 2 МБ")

    for path in sorted(root.rglob("*")):
        rel_parts = path.relative_to(root).parts
        if any(part in SKIP_DIRS or part.startswith("cmake-build-") for part in rel_parts):
            continue
        if not path.is_file():
            continue
        rel = path.relative_to(root).as_posix()
        ext = path.suffix.lower()
        if ext in FORBIDDEN_EXTS:
            errors.append(f"{rel}: [BINARY_IN_REPO] запрещённый тип файла ({ext})")
            continue
        if SDK_HEADER_REL_RE.match(rel) or ext not in SCAN_EXTS:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for idx, line in enumerate(text.splitlines(), start=1):
            for rule_id, msg, rx in STOP_RULES:
                if rx.search(line):
                    errors.append(f"{rel}:{idx}: [{rule_id}] {msg}")
            if ext in UI_EXTS or "R\"" in text:
                if GAMEFACE_CSS_BAD_RE.search(line):
                    warnings.append(f"{rel}:{idx}: [GAMEFACE_CSS] избегайте gap/grid/clamp/clip-path/margin:auto в Cohtml")
                if GAMEFACE_GLYPHS_RE.search(line):
                    warnings.append(f"{rel}:{idx}: [GAMEFACE_GLYPH] символы ✓▲▼×• отсутствуют в Hassle Open Sans (используйте SVG или ASCII)")
        if GAMEFACE_BUTTON_CYR_RE.search(text):
            warnings.append(f"{rel}: [GAMEFACE_BUTTON] избегайте <button> с кириллицей (используйте <div data-ws-action=...>)")


def run_check(root: Path) -> int:
    errors: list[str] = []
    warnings: list[str] = []

    mf_path = root / "config.json"
    if not mf_path.is_file():
        print(f"ERROR: config.json не найден в {root}", file=sys.stderr)
        return 1
    try:
        data = json.loads(mf_path.read_text(encoding="utf-8"))
    except Exception as exc:
        print(f"ERROR: некорректный JSON в config.json: {exc}", file=sys.stderr)
        return 1

    pid = str(data.get("id", "")).strip()
    ver = str(data.get("version", "")).strip()
    if not PLUGIN_ID_RE.match(pid):
        errors.append(f"config.json: [MANIFEST_ID] некорректный id '{pid}' (формат author.slug)")
    if not SEMVER_RE.match(ver):
        errors.append(f"config.json: [MANIFEST_VERSION] некорректная версия '{ver}' (ожидается X.Y.Z)")
    if not str(data.get("name", "")).strip():
        errors.append("config.json: [MANIFEST_NAME] пустое поле name")

    cats = data.get("categories")
    if cats is not None:
        if not isinstance(cats, list) or not cats or any(c not in VALID_CATEGORIES for c in cats):
            errors.append(f"config.json: [MANIFEST_CATEGORY] некорректные categories: {cats!r}")

    if data.get("kind") == "resource_pack":
        check_resource_pack(root, data, errors, warnings)
    else:
        check_mod(root, data, errors, warnings)

    for w in warnings:
        print(f"WARN  {w}")
    for e in errors:
        print(f"ERROR {e}")

    if errors:
        print(f"\nПроверка не пройдена: {len(errors)} ош., {len(warnings)} предупрежд.")
        return 1
    print(f"OK: проверка пройдена ({pid} v{ver}), предупреждений: {len(warnings)}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(run_check(Path.cwd()))
