// ─────────────────────────────────────────────────────────────────
//  rh_workshop_sdk.hpp — опциональная header-only C++17 обёртка
//  поверх C99 ABI Hassle Workshop (rh_workshop_sdk.h, WS_SDK_ABI = 1).
//
//  Предоставляет:
//   - ws::Host         — невладеющая типобезопасная обёртка над const WsHostV1*
//                        с проверкой WS_HOST_HAS и std::string / std::string_view;
//   - ws::Subscription — RAII-владение подписками, командами и таймерами;
//   - ws::Scope        — единый контейнер подписок и alive-токен для task_post /
//                        http_request (безопасная отмена при WorkshopPluginShutdown);
//   - ws::JsEscape     — экранирование UTF-8 строк для подстановки в JS-строки.
//
//  ABI не изменяет и не добавляет зависимостей (только стандартный C++17).
// ─────────────────────────────────────────────────────────────────
#ifndef RH_WORKSHOP_SDK_HPP
#define RH_WORKSHOP_SDK_HPP

#include "rh_workshop_sdk.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ws {

namespace detail {

class CStr {
public:
    explicit CStr(std::string_view sv)
    {
        if (sv.empty()) {
            stack_[0] = '\0';
            ptr_ = stack_;
            return;
        }
        if (sv.size() < sizeof(stack_)) {
            std::memcpy(stack_, sv.data(), sv.size());
            stack_[sv.size()] = '\0';
            ptr_ = stack_;
        } else {
            heap_.assign(sv.data(), sv.size());
            ptr_ = heap_.c_str();
        }
    }

    CStr(const CStr&) = delete;
    CStr& operator=(const CStr&) = delete;

    const char* get() const noexcept { return ptr_; }

private:
    char stack_[256];
    std::string heap_;
    const char* ptr_;
};

class NullableCStr {
public:
    explicit NullableCStr(std::string_view sv)
        : storage_(sv), hasValue_(!sv.empty())
    {}

    NullableCStr(const NullableCStr&) = delete;
    NullableCStr& operator=(const NullableCStr&) = delete;

    const char* get() const noexcept { return hasValue_ ? storage_.get() : nullptr; }

private:
    CStr storage_;
    bool hasValue_;
};

inline std::string_view SafeSv(const char* s) noexcept
{
    return s ? std::string_view(s) : std::string_view{};
}

template <typename Fn>
inline uint32_t ReadHostString(Fn&& fn, std::string& out)
{
    char stack[256]{};
    size_t len = 0u;
    uint32_t rc = fn(stack, sizeof(stack), &len);
    if (rc == WS_OK) {
        out.assign(stack, len);
        return WS_OK;
    }
    if (rc == WS_ERR_BUFFER && len > 0u) {
        std::string tmp(len, '\0');
        size_t got = 0u;
        rc = fn(tmp.data(), tmp.size() + 1u, &got);
        if (rc == WS_OK) {
            tmp.resize(got);
            out = std::move(tmp);
        }
        return rc;
    }
    return rc;
}

class CallbackBoxBase {
public:
    virtual ~CallbackBoxBase() = default;

    void retain() noexcept
    {
        refs_.fetch_add(1u, std::memory_order_acq_rel);
    }

    void release() noexcept
    {
        if (refs_.fetch_sub(1u, std::memory_order_acq_rel) == 1u) {
            delete this;
        }
    }

    void release_owner() noexcept
    {
        active_.store(false, std::memory_order_release);
        release();
    }

    void deactivate() noexcept
    {
        active_.store(false, std::memory_order_release);
    }

    bool is_active() const noexcept
    {
        return active_.load(std::memory_order_acquire);
    }

protected:
    CallbackBoxBase() = default;

private:
    std::atomic<uint32_t> refs_{1u};
    std::atomic<bool> active_{true};
};

class InvokeGuard {
public:
    explicit InvokeGuard(CallbackBoxBase* box) noexcept
        : box_(box)
    {
        if (box_) {
            box_->retain();
            active_ = box_->is_active();
        }
    }

    ~InvokeGuard()
    {
        if (box_) {
            box_->release();
        }
    }

    InvokeGuard(const InvokeGuard&) = delete;
    InvokeGuard& operator=(const InvokeGuard&) = delete;

    bool active() const noexcept { return active_; }

private:
    CallbackBoxBase* box_;
    bool active_ = false;
};

inline void RetireCallbackBox(CallbackBoxBase* box) noexcept
{
    if (!box) return;
    struct RetiredPool {
        std::mutex mu;
        std::vector<CallbackBoxBase*> items;
        std::atomic<bool> alive{true};
        ~RetiredPool()
        {
            alive.store(false, std::memory_order_release);
            std::vector<CallbackBoxBase*> toRelease;
            {
                std::lock_guard<std::mutex> lk(mu);
                toRelease.swap(items);
            }
            for (CallbackBoxBase* b : toRelease) {
                if (b) b->release();
            }
        }
    };
    static RetiredPool pool;
    if (!pool.alive.load(std::memory_order_acquire)) {
        box->release();
        return;
    }
    try {
        std::lock_guard<std::mutex> lk(pool.mu);
        if (pool.alive.load(std::memory_order_acquire)) {
            pool.items.push_back(box);
            return;
        }
    } catch (...) {
    }
    box->release();
}

template <typename Fn>
struct CallbackBox final : CallbackBoxBase {
    explicit CallbackBox(Fn fn_in)
        : fn(std::move(fn_in))
    {}

    Fn fn;
};

template <typename Fn>
struct OneShotBox {
    Fn fn;
    std::shared_ptr<std::atomic<bool>> alive;

    bool is_alive() const noexcept
    {
        return !alive || alive->load(std::memory_order_acquire);
    }
};

} // namespace detail

/// Экранирует UTF-8 строку для безопасной вставки в JS-строковый литерал.
inline std::string JsEscape(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8u);
    for (unsigned char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20u) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

struct HttpRequest {
    uint32_t timeout_ms = 0u;
    std::string method = "GET";
    std::string url;
    std::string headers;
    std::string body;
};

struct HttpResponse {
    uint32_t error = WS_HTTP_OK;
    uint32_t status = 0u;
    std::string headers;
    std::string body;

    bool ok() const noexcept
    {
        return error == WS_HTTP_OK && status >= 200u && status < 300u;
    }
};

struct Notification {
    uint32_t kind = WS_TOAST_INFO;
    uint32_t style = WS_NOTIFY_COMPACT;
    uint32_t duration_ms = WS_NOTIFY_DURATION_DEFAULT;
    int32_t progress = WS_NOTIFY_PROGRESS_NONE;
    std::string tag;
    std::string title;
    std::string text;
    std::string badge;
    std::vector<std::string> facts;
};

struct WorkshopOpenParams {
    uint32_t target = WS_OPEN_CATALOG;
    std::string query;
    std::string mod_id;
    std::string author;
    std::string category;
};

struct CrosshairSpec {
    uint32_t slot = WS_CROSSHAIR_DEFAULT;
    uint32_t size_px = WS_CROSSHAIR_SIZE_DEFAULT;
    std::string weapon_id;
    const void* png_data = nullptr;
    size_t png_len = 0u;

    static CrosshairSpec FromBytes(uint32_t slot_val,
                                   std::string_view png_bytes,
                                   uint32_t size_px_val = WS_CROSSHAIR_SIZE_DEFAULT,
                                   std::string_view weapon_id_val = {})
    {
        CrosshairSpec spec;
        spec.slot = slot_val;
        spec.size_px = size_px_val;
        spec.weapon_id.assign(weapon_id_val);
        spec.png_data = png_bytes.empty() ? nullptr : png_bytes.data();
        spec.png_len = png_bytes.size();
        return spec;
    }
};

struct SettingSpec {
    uint32_t kind = WS_SETTING_BUTTON;
    uint32_t flags = WS_SETTING_FLAG_NONE;
    int32_t min_v = 0;
    int32_t max_v = 100;
    int32_t step = 1;
    uint32_t max_len = 128u;
    double initial_num = 0.0;
    std::string control_id;
    std::string label;
    std::string hint;
    std::string button_text;
    std::string unit;
    std::string placeholder;
    std::string initial_str;
    std::vector<std::string> options;
};

class Host;
class Scope;

/// RAII-владение подпиской, командой или таймером хоста.
class Subscription {
public:
    using UnbindFn = void (*)(const WsHostV1*) noexcept;

    Subscription() noexcept = default;

    ~Subscription()
    {
        reset();
    }

    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;

    Subscription(Subscription&& other) noexcept
        : host_(other.host_)
        , handle_(other.handle_)
        , error_(other.error_)
        , active_(other.active_)
        , box_(other.box_)
        , unbind_(other.unbind_)
    {
        other.host_ = nullptr;
        other.handle_ = WS_INVALID_HANDLE;
        other.error_ = WS_OK;
        other.active_ = false;
        other.box_ = nullptr;
        other.unbind_ = nullptr;
    }

    Subscription& operator=(Subscription&& other) noexcept
    {
        if (this != &other) {
            if (active_ && other.active_ && host_ && host_ == other.host_ &&
                handle_ == WS_INVALID_HANDLE && other.handle_ == WS_INVALID_HANDLE &&
                unbind_ && unbind_ == other.unbind_) {
                active_ = false;
                unbind_ = nullptr;
            }
            reset();
            host_ = other.host_;
            handle_ = other.handle_;
            error_ = other.error_;
            active_ = other.active_;
            box_ = other.box_;
            unbind_ = other.unbind_;
            other.host_ = nullptr;
            other.handle_ = WS_INVALID_HANDLE;
            other.error_ = WS_OK;
            other.active_ = false;
            other.box_ = nullptr;
            other.unbind_ = nullptr;
        }
        return *this;
    }

    static Subscription Failed(uint32_t err) noexcept
    {
        Subscription s;
        s.error_ = err;
        return s;
    }

    bool active() const noexcept { return active_; }
    explicit operator bool() const noexcept { return active_; }
    WsHandle handle() const noexcept { return handle_; }
    uint32_t error() const noexcept { return error_; }

    void reset() noexcept
    {
        bool unremovable = false;
        if (active_) {
            if (host_ && handle_ != WS_INVALID_HANDLE && WS_HOST_HAS(host_, unsubscribe)) {
                host_->unsubscribe(host_, handle_);
            } else if (host_ && unbind_) {
                unbind_(host_);
            } else if (handle_ == WS_INVALID_HANDLE && !unbind_) {
                unremovable = true;
            }
        }
        if (box_) {
            if (unremovable) {
                box_->deactivate();
                detail::RetireCallbackBox(box_);
            } else {
                box_->release_owner();
            }
            box_ = nullptr;
        }
        host_ = nullptr;
        handle_ = WS_INVALID_HANDLE;
        active_ = false;
        unbind_ = nullptr;
    }

private:
    friend class Host;

    Subscription(const WsHostV1* host,
                 WsHandle handle,
                 detail::CallbackBoxBase* box,
                 UnbindFn unbind = nullptr) noexcept
        : host_(host)
        , handle_(handle)
        , error_(WS_OK)
        , active_(true)
        , box_(box)
        , unbind_(unbind)
    {}

    const WsHostV1* host_ = nullptr;
    WsHandle handle_ = WS_INVALID_HANDLE;
    uint32_t error_ = WS_OK;
    bool active_ = false;
    detail::CallbackBoxBase* box_ = nullptr;
    UnbindFn unbind_ = nullptr;
};

/// Невладеющая C++17 обёртка над const WsHostV1*.
class Host {
public:
    explicit Host(const WsHostV1* raw = nullptr) noexcept
        : raw_(raw)
    {}

    bool valid() const noexcept { return raw_ != nullptr; }
    explicit operator bool() const noexcept { return raw_ != nullptr; }
    const WsHostV1* raw() const noexcept { return raw_; }

    uint32_t sdk_abi() const noexcept { return raw_ ? raw_->sdk_abi : 0u; }
    uint32_t struct_size() const noexcept { return raw_ ? raw_->struct_size : 0u; }

    bool check_abi(uint32_t min_abi = WS_SDK_ABI) const noexcept
    {
        return raw_ != nullptr && raw_->sdk_abi >= min_abi;
    }

    // ── Журнал, данные и отписка ──────────────────────────────────

    void log(int level, std::string_view msg) const
    {
        if (!WS_HOST_HAS(raw_, log)) return;
        const detail::CStr m(msg);
        raw_->log(raw_, level, m.get());
    }

    void log_info(std::string_view msg) const { log(WS_LOG_INFO, msg); }
    void log_warn(std::string_view msg) const { log(WS_LOG_WARN, msg); }
    void log_error(std::string_view msg) const { log(WS_LOG_ERROR, msg); }

    uint32_t get_data_dir(std::string& out) const
    {
        if (!WS_HOST_HAS(raw_, get_data_dir)) return WS_ERR_UNSUPPORTED;
        return detail::ReadHostString(
            [this](char* buf, size_t cap, size_t* len) {
                return raw_->get_data_dir(raw_, buf, cap, len);
            },
            out);
    }

    std::optional<std::string> get_data_dir() const
    {
        std::string out;
        if (get_data_dir(out) != WS_OK) return std::nullopt;
        return out;
    }

    uint32_t unsubscribe(WsHandle handle) const noexcept
    {
        if (!WS_HOST_HAS(raw_, unsubscribe)) return WS_ERR_UNSUPPORTED;
        return raw_->unsubscribe(raw_, handle);
    }

    // ── Чат и команды ────────────────────────────────────────────

    Subscription chat_subscribe(std::function<void(std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, chat_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* line, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(line));
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->chat_subscribe(raw_, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    uint32_t chat_post(std::string_view text) const
    {
        if (!WS_HOST_HAS(raw_, chat_post)) return WS_ERR_UNSUPPORTED;
        const detail::CStr t(text);
        return raw_->chat_post(raw_, t.get());
    }

    Subscription command_register(std::string_view name,
                                  std::function<void(std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, command_register)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* args, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(args));
            }
        };

        const detail::CStr n(name);
        const uint32_t rc = raw_->command_register(raw_, n.get(), trampoline, box);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, WS_INVALID_HANDLE, box);
    }

    Subscription command_register_raw(std::string_view name_with_slash,
                                      std::function<void(std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, command_register_raw)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* args, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(args));
            }
        };

        const detail::CStr n(name_with_slash);
        const uint32_t rc = raw_->command_register_raw(raw_, n.get(), trampoline, box);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, WS_INVALID_HANDLE, box);
    }

    uint32_t send_command(std::string_view cmd) const
    {
        if (!WS_HOST_HAS(raw_, send_command)) return WS_ERR_UNSUPPORTED;
        const detail::CStr c(cmd);
        return raw_->send_command(raw_, c.get());
    }

    // ── UI игры (cohtml) ─────────────────────────────────────────

    Subscription ui_subscribe(std::function<void(void*, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, ui_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(void*, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](void* view, const char* script, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(view, detail::SafeSv(script));
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->ui_subscribe(raw_, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    void ui_execute(void* view, std::string_view script) const
    {
        if (!WS_HOST_HAS(raw_, ui_execute)) return;
        const detail::CStr s(script);
        raw_->ui_execute(raw_, view, s.get());
    }

    // ── Сессия и жизненный цикл ──────────────────────────────────

    uint32_t session_info(WsSessionInfo& out) const noexcept
    {
        if (!WS_HOST_HAS(raw_, session_info)) return WS_ERR_UNSUPPORTED;
        std::memset(&out, 0, sizeof(out));
        out.struct_size = sizeof(WsSessionInfo);
        return raw_->session_info(raw_, &out);
    }

    std::optional<WsSessionInfo> session_info() const noexcept
    {
        WsSessionInfo out{};
        if (session_info(out) != WS_OK) return std::nullopt;
        return out;
    }

    Subscription event_subscribe(uint32_t event,
                                 std::function<void(uint32_t, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, event_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(uint32_t, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](uint32_t ev, const char* payload, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(ev, detail::SafeSv(payload));
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->event_subscribe(raw_, event, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    // ── Фоновые задачи и сеть ────────────────────────────────────

    uint32_t task_post(std::function<void()> cb,
                       std::shared_ptr<std::atomic<bool>> alive = {}) const
    {
        if (!WS_HOST_HAS(raw_, task_post)) return WS_ERR_UNSUPPORTED;
        if (!cb) return WS_ERR_ARGUMENT;

        using Box = detail::OneShotBox<std::function<void()>>;
        auto box = std::make_unique<Box>(Box{std::move(cb), std::move(alive)});
        auto trampoline = [](void* ud) {
            std::unique_ptr<Box> owned(static_cast<Box*>(ud));
            if (owned && owned->is_alive() && owned->fn) {
                owned->fn();
            }
        };

        const uint32_t rc = raw_->task_post(raw_, trampoline, box.get());
        if (rc == WS_OK) {
            box.release();
        }
        return rc;
    }

    Subscription task_timer(uint32_t interval_ms, std::function<void()> cb) const
    {
        if (!WS_HOST_HAS(raw_, task_timer)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void()>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn();
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->task_timer(raw_, interval_ms, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    Subscription task_post_delayed(uint32_t delay_ms, std::function<void()> cb) const
    {
        if (!WS_HOST_HAS(raw_, task_post_delayed)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void()>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn();
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->task_post_delayed(raw_, delay_ms, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    uint32_t task_post_main(std::function<void()> cb,
                            std::shared_ptr<std::atomic<bool>> alive = {}) const
    {
        if (!WS_HOST_HAS(raw_, task_post_main)) return WS_ERR_UNSUPPORTED;
        if (!cb) return WS_ERR_ARGUMENT;

        using Box = detail::OneShotBox<std::function<void()>>;
        auto box = std::make_unique<Box>(Box{std::move(cb), std::move(alive)});
        auto trampoline = [](void* ud) {
            std::unique_ptr<Box> owned(static_cast<Box*>(ud));
            if (owned && owned->is_alive() && owned->fn) {
                owned->fn();
            }
        };

        const uint32_t rc = raw_->task_post_main(raw_, trampoline, box.get());
        if (rc == WS_OK) {
            box.release();
        }
        return rc;
    }

    uint32_t http_request(const HttpRequest& req,
                          std::function<void(const HttpResponse&)> cb,
                          std::shared_ptr<std::atomic<bool>> alive = {}) const
    {
        if (!WS_HOST_HAS(raw_, http_request)) return WS_ERR_UNSUPPORTED;
        if (!cb) return WS_ERR_ARGUMENT;

        using Box = detail::OneShotBox<std::function<void(const HttpResponse&)>>;
        auto box = std::make_unique<Box>(Box{std::move(cb), std::move(alive)});
        auto trampoline = [](const WsHttpResponse* rawResp, void* ud) {
            std::unique_ptr<Box> owned(static_cast<Box*>(ud));
            if (!owned || !owned->is_alive() || !owned->fn || !rawResp) return;
            HttpResponse resp;
            resp.error = rawResp->error;
            resp.status = rawResp->status;
            if (rawResp->headers) {
                resp.headers.assign(rawResp->headers);
            }
            if (rawResp->body && rawResp->body_len > 0u) {
                resp.body.assign(static_cast<const char*>(rawResp->body), rawResp->body_len);
            }
            owned->fn(resp);
        };

        const detail::CStr method(req.method.empty() ? std::string_view("GET") : std::string_view(req.method));
        const detail::CStr url(req.url);
        const detail::NullableCStr headers(req.headers);

        WsHttpRequest rawReq{};
        rawReq.struct_size = sizeof(WsHttpRequest);
        rawReq.timeout_ms = req.timeout_ms;
        rawReq.method = method.get();
        rawReq.url = url.get();
        rawReq.headers = headers.get();
        rawReq.body = req.body.empty() ? nullptr : req.body.data();
        rawReq.body_len = req.body.size();

        const uint32_t rc = raw_->http_request(raw_, &rawReq, trampoline, box.get());
        if (rc == WS_OK) {
            box.release();
        }
        return rc;
    }

    uint32_t http_get(std::string_view url,
                      std::function<void(const HttpResponse&)> cb,
                      uint32_t timeout_ms = 0u,
                      std::string_view headers = {},
                      std::shared_ptr<std::atomic<bool>> alive = {}) const
    {
        HttpRequest req;
        req.timeout_ms = timeout_ms;
        req.method = "GET";
        req.url.assign(url);
        req.headers.assign(headers);
        return http_request(req, std::move(cb), std::move(alive));
    }

    uint32_t http_post(std::string_view url,
                       std::string_view body,
                       std::function<void(const HttpResponse&)> cb,
                       std::string_view headers = {},
                       uint32_t timeout_ms = 0u,
                       std::shared_ptr<std::atomic<bool>> alive = {}) const
    {
        HttpRequest req;
        req.timeout_ms = timeout_ms;
        req.method = "POST";
        req.url.assign(url);
        req.headers.assign(headers);
        req.body.assign(body);
        return http_request(req, std::move(cb), std::move(alive));
    }

    // ── Настройки на вкладке «МОДЫ» ──────────────────────────────

    uint32_t settings_add_button(std::string_view control_id, std::string_view label) const
    {
        if (!WS_HOST_HAS(raw_, settings_add_button)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        const detail::CStr lbl(label);
        return raw_->settings_add_button(raw_, id.get(), lbl.get());
    }

    uint32_t settings_add_toggle(std::string_view control_id,
                                 std::string_view label,
                                 bool initial) const
    {
        if (!WS_HOST_HAS(raw_, settings_add_toggle)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        const detail::CStr lbl(label);
        return raw_->settings_add_toggle(raw_, id.get(), lbl.get(), initial ? 1 : 0);
    }

    uint32_t settings_add_slider(std::string_view control_id,
                                 std::string_view label,
                                 int min_v,
                                 int max_v,
                                 int step,
                                 int initial) const
    {
        if (!WS_HOST_HAS(raw_, settings_add_slider)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        const detail::CStr lbl(label);
        return raw_->settings_add_slider(raw_, id.get(), lbl.get(), min_v, max_v, step, initial);
    }

    uint32_t settings_set(std::string_view control_id, double value) const
    {
        if (!WS_HOST_HAS(raw_, settings_set)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        return raw_->settings_set(raw_, id.get(), value);
    }

    /// Регистрирует единый обработчик настроек плагина (заменяет предыдущий).
    Subscription settings_on_event(std::function<void(std::string_view, double)> cb) const
    {
        if (!WS_HOST_HAS(raw_, settings_on_event)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, double)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* control_id, double value, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(control_id), value);
            }
        };

        const uint32_t rc = raw_->settings_on_event(raw_, trampoline, box);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        auto unbind = [](const WsHostV1* h) noexcept {
            if (WS_HOST_HAS(h, settings_on_event)) {
                h->settings_on_event(h, nullptr, nullptr);
            }
        };
        return Subscription(raw_, WS_INVALID_HANDLE, box, unbind);
    }

    uint32_t settings_add_ex(const SettingSpec& spec) const
    {
        if (!WS_HOST_HAS(raw_, settings_add_ex)) return WS_ERR_UNSUPPORTED;

        std::string joinedOpts;
        for (size_t i = 0; i < spec.options.size(); ++i) {
            if (i > 0u) joinedOpts.push_back('\n');
            joinedOpts += spec.options[i];
        }

        const detail::CStr cid(spec.control_id);
        const detail::CStr lbl(spec.label);
        const detail::NullableCStr hint(spec.hint);
        const detail::NullableCStr btnText(spec.button_text);
        const detail::NullableCStr unit(spec.unit);
        const detail::NullableCStr ph(spec.placeholder);
        const detail::NullableCStr initStr(spec.initial_str);
        const detail::NullableCStr opts(joinedOpts);

        WsSettingSpec rawSpec{};
        rawSpec.struct_size = sizeof(WsSettingSpec);
        rawSpec.kind = spec.kind;
        rawSpec.flags = spec.flags;
        rawSpec.min_v = spec.min_v;
        rawSpec.max_v = spec.max_v;
        rawSpec.step = spec.step;
        rawSpec.max_len = spec.max_len;
        rawSpec.initial_num = spec.initial_num;
        rawSpec.control_id = cid.get();
        rawSpec.label = lbl.get();
        rawSpec.hint = hint.get();
        rawSpec.button_text = btnText.get();
        rawSpec.unit = unit.get();
        rawSpec.placeholder = ph.get();
        rawSpec.initial_str = initStr.get();
        rawSpec.options = opts.get();
        return raw_->settings_add_ex(raw_, &rawSpec);
    }

    uint32_t settings_add_section(std::string_view control_id,
                                  std::string_view label,
                                  std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_SECTION;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_add_info(std::string_view control_id,
                               std::string_view label,
                               std::string_view initial_value,
                               std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_INFO;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.initial_str.assign(initial_value);
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_add_select(std::string_view control_id,
                                 std::string_view label,
                                 const std::vector<std::string>& options,
                                 int initial_index = 0,
                                 std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_SELECT;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.options = options;
        s.initial_num = static_cast<double>(initial_index);
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_add_text(std::string_view control_id,
                               std::string_view label,
                               std::string_view initial_value = {},
                               std::string_view placeholder = {},
                               uint32_t max_len = 128u,
                               bool password = false,
                               std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_TEXT;
        s.flags = password ? WS_SETTING_FLAG_PASSWORD : WS_SETTING_FLAG_NONE;
        s.max_len = max_len;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.initial_str.assign(initial_value);
        s.placeholder.assign(placeholder);
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_add_keybind(std::string_view control_id,
                                  std::string_view label,
                                  uint32_t initial_vk = 0u,
                                  uint32_t initial_mods = WS_MOD_NONE,
                                  std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_KEYBIND;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.initial_num = static_cast<double>(WS_KEYBIND_PACK(initial_vk, initial_mods));
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_add_color(std::string_view control_id,
                                std::string_view label,
                                uint32_t initial_rgb = 0x00D9E8u,
                                std::string_view hint = {}) const
    {
        SettingSpec s;
        s.kind = WS_SETTING_COLOR;
        s.control_id.assign(control_id);
        s.label.assign(label);
        s.initial_num = static_cast<double>(initial_rgb & 0xFFFFFFu);
        s.hint.assign(hint);
        return settings_add_ex(s);
    }

    uint32_t settings_set_str(std::string_view control_id, std::string_view value) const
    {
        if (!WS_HOST_HAS(raw_, settings_set_str)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        const detail::CStr val(value);
        return raw_->settings_set_str(raw_, id.get(), val.get());
    }

    uint32_t settings_set_flags(std::string_view control_id, uint32_t flags) const
    {
        if (!WS_HOST_HAS(raw_, settings_set_flags)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(control_id);
        return raw_->settings_set_flags(raw_, id.get(), flags);
    }

    /// Регистрирует обработчик строковых изменений (TEXT, COLOR "#RRGGBB").
    Subscription settings_on_str_event(
        std::function<void(std::string_view, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, settings_on_str_event)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* control_id, const char* value, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(control_id), detail::SafeSv(value));
            }
        };

        const uint32_t rc = raw_->settings_on_str_event(raw_, trampoline, box);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        auto unbind = [](const WsHostV1* h) noexcept {
            if (WS_HOST_HAS(h, settings_on_str_event)) {
                h->settings_on_str_event(h, nullptr, nullptr);
            }
        };
        return Subscription(raw_, WS_INVALID_HANDLE, box, unbind);
    }

    /// Подписка на числовые/кнопочные события настроек с WsHandle (control_id = "" — все контролы).
    Subscription settings_subscribe(
        std::string_view control_id,
        std::function<void(std::string_view, double)> cb) const
    {
        if (!WS_HOST_HAS(raw_, settings_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, double)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* cid, double value, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(cid), value);
            }
        };

        const detail::NullableCStr cid(control_id);
        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->settings_subscribe(raw_, cid.get(), trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    Subscription settings_on(std::string_view control_id, std::function<void(double)> cb) const
    {
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);
        return settings_subscribe(control_id, [fn = std::move(cb)](std::string_view, double value) {
            fn(value);
        });
    }

    /// Подписка на строковые события настроек (TEXT, COLOR) с WsHandle (control_id = "" — все контролы).
    Subscription settings_subscribe_str(
        std::string_view control_id,
        std::function<void(std::string_view, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, settings_subscribe_str)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* cid, const char* value, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(cid), detail::SafeSv(value));
            }
        };

        const detail::NullableCStr cid(control_id);
        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->settings_subscribe_str(raw_, cid.get(), trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    Subscription settings_on_str(std::string_view control_id, std::function<void(std::string_view)> cb) const
    {
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);
        return settings_subscribe_str(
            control_id, [fn = std::move(cb)](std::string_view, std::string_view value) {
                fn(value);
            });
    }

    // ── Позиция игрока ───────────────────────────────────────────

    Subscription position_subscribe(uint32_t min_interval_ms,
                                    float min_dist,
                                    std::function<void(float, float, float, int)> cb) const
    {
        if (!WS_HOST_HAS(raw_, position_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(float, float, float, int)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](float x, float y, float z, int interior, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(x, y, z, interior);
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->position_subscribe(raw_, min_interval_ms, min_dist, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    // ── Страницы UI плагина ──────────────────────────────────────

    uint32_t ui_page_register(std::string_view page_id, std::string_view html) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_register)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        const detail::CStr body(html);
        return raw_->ui_page_register(raw_, id.get(), body.get());
    }

    uint32_t ui_page_unregister(std::string_view page_id) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_unregister)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        return raw_->ui_page_unregister(raw_, id.get());
    }

    uint32_t ui_page_show(std::string_view page_id) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_show)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        return raw_->ui_page_show(raw_, id.get());
    }

    uint32_t ui_page_hide(std::string_view page_id) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_hide)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        return raw_->ui_page_hide(raw_, id.get());
    }

    uint32_t ui_page_eval(std::string_view page_id, std::string_view script) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_eval)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        const detail::CStr js(script);
        return raw_->ui_page_eval(raw_, id.get(), js.get());
    }

    uint32_t ui_page_post_message(std::string_view page_id,
                                  std::string_view event,
                                  std::string_view json_payload = {}) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_post_message)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        const detail::CStr ev(event);
        const detail::NullableCStr payload(json_payload);
        return raw_->ui_page_post_message(raw_, id.get(), ev.get(), payload.get());
    }

    uint32_t ui_page_set_options(std::string_view page_id, uint32_t flags) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_set_options)) return WS_ERR_UNSUPPORTED;
        const detail::CStr id(page_id);
        return raw_->ui_page_set_options(raw_, id.get(), flags);
    }

    /// Регистрирует единый обработчик событий страниц плагина (заменяет предыдущий).
    Subscription ui_page_on_event(
        std::function<void(std::string_view, std::string_view, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_on_event)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, std::string_view, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* page_id, const char* event, const char* payload, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(page_id), detail::SafeSv(event), detail::SafeSv(payload));
            }
        };

        const uint32_t rc = raw_->ui_page_on_event(raw_, trampoline, box);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        auto unbind = [](const WsHostV1* h) noexcept {
            if (WS_HOST_HAS(h, ui_page_on_event)) {
                h->ui_page_on_event(h, nullptr, nullptr);
            }
        };
        return Subscription(raw_, WS_INVALID_HANDLE, box, unbind);
    }

    /// Подписка на события страниц с WsHandle и опциональными фильтрами page_id / event ("" — любые).
    Subscription ui_page_subscribe(
        std::string_view page_id,
        std::string_view event,
        std::function<void(std::string_view, std::string_view, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, std::string_view, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* pid, const char* ev, const char* payload, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(pid), detail::SafeSv(ev), detail::SafeSv(payload));
            }
        };

        const detail::NullableCStr pid(page_id);
        const detail::NullableCStr ev(event);
        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->ui_page_subscribe(raw_, pid.get(), ev.get(), trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    Subscription ui_page_on(std::string_view page_id,
                            std::string_view event,
                            std::function<void(std::string_view)> cb) const
    {
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);
        return ui_page_subscribe(
            page_id,
            event,
            [fn = std::move(cb)](std::string_view, std::string_view, std::string_view payload) {
                fn(payload);
            });
    }

    uint32_t ui_page_mount(std::string_view page_id,
                           std::string_view parent_plugin_id,
                           std::string_view parent_page_id,
                           std::string_view slot_name) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_mount)) return WS_ERR_UNSUPPORTED;
        const detail::CStr p(page_id);
        const detail::CStr pp(parent_plugin_id);
        const detail::CStr ppp(parent_page_id);
        const detail::CStr sl(slot_name);
        return raw_->ui_page_mount(raw_, p.get(), pp.get(), ppp.get(), sl.get());
    }

    uint32_t ui_page_unmount(std::string_view page_id) const
    {
        if (!WS_HOST_HAS(raw_, ui_page_unmount)) return WS_ERR_UNSUPPORTED;
        const detail::CStr p(page_id);
        return raw_->ui_page_unmount(raw_, p.get());
    }

    // ── Состояние игры, окна, хоткеи, буфер, события ─────────────

    bool game_is_focused() const noexcept
    {
        if (!WS_HOST_HAS(raw_, game_is_focused)) return false;
        return raw_->game_is_focused(raw_) != 0;
    }

    bool window_is_open(std::string_view window_name) const
    {
        if (!WS_HOST_HAS(raw_, window_is_open)) return false;
        const detail::CStr name(window_name);
        return raw_->window_is_open(raw_, name.get()) != 0;
    }

    Subscription hotkey_register(uint32_t key_code,
                                 uint32_t modifiers,
                                 std::function<bool(uint32_t, uint32_t)> cb) const
    {
        if (!WS_HOST_HAS(raw_, hotkey_register)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<bool(uint32_t, uint32_t)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](uint32_t key, uint32_t mods, void* ud) -> int {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (!guard.active()) return 0;
            return b->fn(key, mods) ? 1 : 0;
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->hotkey_register(raw_, key_code, modifiers, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    Subscription hotkey_register_ex(uint32_t key_code,
                                    uint32_t modifiers,
                                    uint32_t flags,
                                    std::function<bool(uint32_t, uint32_t, uint32_t)> cb) const
    {
        if (!WS_HOST_HAS(raw_, hotkey_register_ex)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<bool(uint32_t, uint32_t, uint32_t)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](uint32_t key, uint32_t mods, uint32_t ev, void* ud) -> int {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (!guard.active()) return 0;
            return b->fn(key, mods, ev) ? 1 : 0;
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->hotkey_register_ex(raw_, key_code, modifiers, flags, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    uint32_t clipboard_read(std::string& out) const
    {
        if (!WS_HOST_HAS(raw_, clipboard_read)) return WS_ERR_UNSUPPORTED;
        return detail::ReadHostString(
            [this](char* buf, size_t cap, size_t* len) {
                return raw_->clipboard_read(raw_, buf, cap, len);
            },
            out);
    }

    std::optional<std::string> clipboard_read() const
    {
        std::string out;
        if (clipboard_read(out) != WS_OK) return std::nullopt;
        return out;
    }

    uint32_t clipboard_write(std::string_view text) const
    {
        if (!WS_HOST_HAS(raw_, clipboard_write)) return WS_ERR_UNSUPPORTED;
        const detail::CStr t(text);
        return raw_->clipboard_write(raw_, t.get());
    }

    uint32_t send_client_event(std::string_view event_name, std::string_view args_json) const
    {
        if (!WS_HOST_HAS(raw_, send_client_event)) return WS_ERR_UNSUPPORTED;
        const detail::CStr ev(event_name);
        const detail::CStr args(args_json);
        return raw_->send_client_event(raw_, ev.get(), args.get());
    }

    uint32_t send_interact_key() const noexcept
    {
        if (!WS_HOST_HAS(raw_, send_interact_key)) return WS_ERR_UNSUPPORTED;
        return raw_->send_interact_key(raw_);
    }

    // ── SharedPreferences (prefs_*) ──────────────────────────────

    uint32_t prefs_get_str(std::string_view key, std::string& out) const
    {
        if (!WS_HOST_HAS(raw_, prefs_get_str)) return WS_ERR_UNSUPPORTED;
        const detail::CStr k(key);
        return detail::ReadHostString(
            [this, &k](char* buf, size_t cap, size_t* len) {
                return raw_->prefs_get_str(raw_, k.get(), buf, cap, len);
            },
            out);
    }

    std::optional<std::string> prefs_get_str(std::string_view key) const
    {
        std::string out;
        if (prefs_get_str(key, out) != WS_OK) return std::nullopt;
        return out;
    }

    std::string prefs_get_str_or(std::string_view key, std::string_view fallback) const
    {
        std::string out;
        if (prefs_get_str(key, out) == WS_OK) return out;
        return std::string(fallback);
    }

    uint32_t prefs_set_str(std::string_view key, std::string_view value) const
    {
        if (!WS_HOST_HAS(raw_, prefs_set_str)) return WS_ERR_UNSUPPORTED;
        const detail::CStr k(key);
        const detail::CStr v(value);
        return raw_->prefs_set_str(raw_, k.get(), v.get());
    }

    uint32_t prefs_get_num(std::string_view key, double& out) const
    {
        if (!WS_HOST_HAS(raw_, prefs_get_num)) return WS_ERR_UNSUPPORTED;
        const detail::CStr k(key);
        return raw_->prefs_get_num(raw_, k.get(), &out);
    }

    std::optional<double> prefs_get_num(std::string_view key) const
    {
        double out = 0.0;
        if (prefs_get_num(key, out) != WS_OK) return std::nullopt;
        return out;
    }

    double prefs_get_num_or(std::string_view key, double fallback) const
    {
        double out = fallback;
        if (prefs_get_num(key, out) == WS_OK) return out;
        return fallback;
    }

    uint32_t prefs_set_num(std::string_view key, double value) const
    {
        if (!WS_HOST_HAS(raw_, prefs_set_num)) return WS_ERR_UNSUPPORTED;
        const detail::CStr k(key);
        return raw_->prefs_set_num(raw_, k.get(), value);
    }

    bool prefs_get_bool(std::string_view key, bool fallback = false) const
    {
        double out = 0.0;
        if (prefs_get_num(key, out) == WS_OK) return out != 0.0;
        return fallback;
    }

    uint32_t prefs_set_bool(std::string_view key, bool value) const
    {
        return prefs_set_num(key, value ? 1.0 : 0.0);
    }

    int prefs_get_int(std::string_view key, int fallback = 0) const
    {
        double out = 0.0;
        if (prefs_get_num(key, out) != WS_OK) return fallback;
        return static_cast<int>(out + (out >= 0.0 ? 0.5 : -0.5));
    }

    uint32_t prefs_set_int(std::string_view key, int value) const
    {
        return prefs_set_num(key, static_cast<double>(value));
    }

    uint32_t prefs_remove(std::string_view key) const
    {
        if (!WS_HOST_HAS(raw_, prefs_remove)) return WS_ERR_UNSUPPORTED;
        const detail::CStr k(key);
        return raw_->prefs_remove(raw_, k.get());
    }

    // ── Группа плагинов автора (author_*) ────────────────────────

    uint32_t author_get_data_dir(std::string& out) const
    {
        if (!WS_HOST_HAS(raw_, author_get_data_dir)) return WS_ERR_UNSUPPORTED;
        return detail::ReadHostString(
            [this](char* buf, size_t cap, size_t* len) {
                return raw_->author_get_data_dir(raw_, buf, cap, len);
            },
            out);
    }

    std::optional<std::string> author_get_data_dir() const
    {
        std::string out;
        if (author_get_data_dir(out) != WS_OK) return std::nullopt;
        return out;
    }

    uint32_t author_publish(std::string_view topic,
                            std::string_view payload,
                            uint32_t flags = WS_IPC_NONE) const
    {
        if (!WS_HOST_HAS(raw_, author_publish)) return WS_ERR_UNSUPPORTED;
        const detail::CStr t(topic);
        const detail::CStr p(payload);
        return raw_->author_publish(raw_, t.get(), p.get(), flags);
    }

    uint32_t author_clear_sticky(std::string_view topic) const
    {
        if (!WS_HOST_HAS(raw_, author_publish)) return WS_ERR_UNSUPPORTED;
        const detail::CStr t(topic);
        return raw_->author_publish(raw_, t.get(), nullptr, WS_IPC_STICKY);
    }

    Subscription author_subscribe(
        std::string_view topic,
        std::function<void(std::string_view, std::string_view, std::string_view)> cb) const
    {
        if (!WS_HOST_HAS(raw_, author_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(std::string_view, std::string_view, std::string_view)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](const char* sender, const char* top, const char* payload, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active()) {
                b->fn(detail::SafeSv(sender), detail::SafeSv(top), detail::SafeSv(payload));
            }
        };

        const detail::CStr t(topic);
        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->author_subscribe(raw_, t.get(), trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    bool author_is_loaded(std::string_view plugin_id) const
    {
        if (!WS_HOST_HAS(raw_, author_is_loaded)) return false;
        const detail::CStr id(plugin_id);
        return raw_->author_is_loaded(raw_, id.get()) != 0;
    }

    // ── Уведомления и окно Workshop ──────────────────────────────

    uint32_t notify_toast(std::string_view title,
                          std::string_view text,
                          uint32_t kind = WS_TOAST_INFO) const
    {
        if (!WS_HOST_HAS(raw_, notify_toast)) return WS_ERR_UNSUPPORTED;
        const detail::CStr ti(title);
        const detail::CStr tx(text);
        return raw_->notify_toast(raw_, ti.get(), tx.get(), kind);
    }

    uint32_t notify_ex(const Notification& notif) const
    {
        if (!WS_HOST_HAS(raw_, notify_ex)) return WS_ERR_UNSUPPORTED;

        std::string joinedFacts;
        for (size_t i = 0; i < notif.facts.size(); ++i) {
            if (i > 0u) joinedFacts.push_back('\n');
            joinedFacts += notif.facts[i];
        }

        const detail::NullableCStr tag(notif.tag);
        const detail::CStr title(notif.title);
        const detail::NullableCStr text(notif.text);
        const detail::NullableCStr badge(notif.badge);
        const detail::NullableCStr facts(joinedFacts);

        WsNotification rawNotif{};
        rawNotif.struct_size = sizeof(WsNotification);
        rawNotif.kind = notif.kind;
        rawNotif.style = notif.style;
        rawNotif.duration_ms = notif.duration_ms;
        rawNotif.progress = notif.progress;
        rawNotif.tag = tag.get();
        rawNotif.title = title.get();
        rawNotif.text = text.get();
        rawNotif.badge = badge.get();
        rawNotif.facts = facts.get();
        return raw_->notify_ex(raw_, &rawNotif);
    }

    uint32_t notify_dismiss(std::string_view tag = {}) const
    {
        if (!WS_HOST_HAS(raw_, notify_dismiss)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr t(tag);
        return raw_->notify_dismiss(raw_, t.get());
    }

    uint32_t workshop_open() const noexcept
    {
        if (!WS_HOST_HAS(raw_, workshop_open)) return WS_ERR_UNSUPPORTED;
        return raw_->workshop_open(raw_, nullptr);
    }

    uint32_t workshop_open(const WorkshopOpenParams& params) const
    {
        if (!WS_HOST_HAS(raw_, workshop_open)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr q(params.query);
        const detail::NullableCStr mid(params.mod_id);
        const detail::NullableCStr auth(params.author);
        const detail::NullableCStr cat(params.category);

        WsWorkshopOpenParams rawParams{};
        rawParams.struct_size = sizeof(WsWorkshopOpenParams);
        rawParams.target = params.target;
        rawParams.query = q.get();
        rawParams.mod_id = mid.get();
        rawParams.author = auth.get();
        rawParams.category = cat.get();
        return raw_->workshop_open(raw_, &rawParams);
    }

    // ── Прицелы и визуал оружия/персонажа/транспорта ─────────────

    uint32_t crosshair_set(const CrosshairSpec& spec) const
    {
        if (!WS_HOST_HAS(raw_, crosshair_set)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr wid(spec.weapon_id);

        WsCrosshairSpec rawSpec{};
        rawSpec.struct_size = sizeof(WsCrosshairSpec);
        rawSpec.slot = spec.slot;
        rawSpec.size_px = spec.size_px;
        rawSpec.reserved = 0u;
        rawSpec.weapon_id = wid.get();
        rawSpec.png_data = spec.png_data;
        rawSpec.png_len = spec.png_len;
        return raw_->crosshair_set(raw_, &rawSpec);
    }

    uint32_t crosshair_clear(uint32_t slot = WS_CROSSHAIR_ALL,
                             std::string_view weapon_id = {}) const
    {
        if (!WS_HOST_HAS(raw_, crosshair_clear)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr wid(weapon_id);
        return raw_->crosshair_clear(raw_, slot, wid.get());
    }

    uint32_t weapon_icon_set(std::string_view weapon_id,
                             const void* png_data,
                             size_t png_len) const
    {
        if (!WS_HOST_HAS(raw_, weapon_icon_set)) return WS_ERR_UNSUPPORTED;
        const detail::CStr wid(weapon_id);
        return raw_->weapon_icon_set(raw_, wid.get(), png_data, png_len);
    }

    uint32_t weapon_icon_set(std::string_view weapon_id, std::string_view png_bytes) const
    {
        return weapon_icon_set(weapon_id, png_bytes.empty() ? nullptr : png_bytes.data(), png_bytes.size());
    }

    uint32_t weapon_icon_clear(std::string_view weapon_id = {}) const
    {
        if (!WS_HOST_HAS(raw_, weapon_icon_clear)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr wid(weapon_id);
        return raw_->weapon_icon_clear(raw_, wid.get());
    }

    uint32_t weapon_skin_set(std::string_view weapon_name,
                             const void* png_data,
                             size_t png_len) const
    {
        if (!WS_HOST_HAS(raw_, weapon_skin_set)) return WS_ERR_UNSUPPORTED;
        const detail::CStr wn(weapon_name);
        return raw_->weapon_skin_set(raw_, wn.get(), png_data, png_len);
    }

    uint32_t weapon_skin_set(std::string_view weapon_name, std::string_view png_bytes) const
    {
        return weapon_skin_set(weapon_name, png_bytes.empty() ? nullptr : png_bytes.data(), png_bytes.size());
    }

    uint32_t weapon_skin_clear(std::string_view weapon_name = {}) const
    {
        if (!WS_HOST_HAS(raw_, weapon_skin_clear)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr wn(weapon_name);
        return raw_->weapon_skin_clear(raw_, wn.get());
    }

    uint32_t player_skin_set(int32_t skin_id) const noexcept
    {
        if (!WS_HOST_HAS(raw_, player_skin_set)) return WS_ERR_UNSUPPORTED;
        return raw_->player_skin_set(raw_, skin_id);
    }

    uint32_t player_skin_reset() const noexcept
    {
        if (!WS_HOST_HAS(raw_, player_skin_reset)) return WS_ERR_UNSUPPORTED;
        return raw_->player_skin_reset(raw_);
    }

    uint32_t player_skin_get(int32_t& current_id, int32_t& original_id) const noexcept
    {
        if (!WS_HOST_HAS(raw_, player_skin_get)) return WS_ERR_UNSUPPORTED;
        return raw_->player_skin_get(raw_, &current_id, &original_id);
    }

    uint32_t vehicle_badge_set(std::string_view badge_name,
                               const void* png_data,
                               size_t png_len) const
    {
        if (!WS_HOST_HAS(raw_, vehicle_badge_set)) return WS_ERR_UNSUPPORTED;
        const detail::CStr bn(badge_name);
        return raw_->vehicle_badge_set(raw_, bn.get(), png_data, png_len);
    }

    uint32_t vehicle_badge_set(std::string_view badge_name, std::string_view png_bytes) const
    {
        return vehicle_badge_set(badge_name, png_bytes.empty() ? nullptr : png_bytes.data(), png_bytes.size());
    }

    uint32_t vehicle_badge_clear(std::string_view badge_name = {}) const
    {
        if (!WS_HOST_HAS(raw_, vehicle_badge_clear)) return WS_ERR_UNSUPPORTED;
        const detail::NullableCStr bn(badge_name);
        return raw_->vehicle_badge_clear(raw_, bn.get());
    }

    // ── Транспорт, игрок и capabilities ──────────────────────────

    uint32_t vehicle_get_state(WsVehicleState& out) const noexcept
    {
        if (!WS_HOST_HAS(raw_, vehicle_get_state)) return WS_ERR_UNSUPPORTED;
        std::memset(&out, 0, sizeof(out));
        out.struct_size = sizeof(WsVehicleState);
        return raw_->vehicle_get_state(raw_, &out);
    }

    std::optional<WsVehicleState> vehicle_get_state() const noexcept
    {
        WsVehicleState out{};
        if (vehicle_get_state(out) != WS_OK) return std::nullopt;
        return out;
    }

    Subscription vehicle_subscribe(
        std::function<void(uint32_t, const WsVehicleState&)> cb) const
    {
        if (!WS_HOST_HAS(raw_, vehicle_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(uint32_t, const WsVehicleState&)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](uint32_t reason, const WsVehicleState* st, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active() && st) {
                b->fn(reason, *st);
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->vehicle_subscribe(raw_, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    uint32_t vehicle_action(uint32_t action) const noexcept
    {
        if (!WS_HOST_HAS(raw_, vehicle_action)) return WS_ERR_UNSUPPORTED;
        return raw_->vehicle_action(raw_, action);
    }

    uint32_t vehicle_refuel(uint32_t fuel_type = WS_VEH_FUEL_UNKNOWN,
                            uint32_t fill_percent = 100u) const noexcept
    {
        if (!WS_HOST_HAS(raw_, vehicle_refuel)) return WS_ERR_UNSUPPORTED;
        return raw_->vehicle_refuel(raw_, fuel_type, fill_percent);
    }

    uint32_t player_get_state(WsPlayerState& out) const noexcept
    {
        if (!WS_HOST_HAS(raw_, player_get_state)) return WS_ERR_UNSUPPORTED;
        std::memset(&out, 0, sizeof(out));
        out.struct_size = sizeof(WsPlayerState);
        return raw_->player_get_state(raw_, &out);
    }

    std::optional<WsPlayerState> player_get_state() const noexcept
    {
        WsPlayerState out{};
        if (player_get_state(out) != WS_OK) return std::nullopt;
        return out;
    }

    Subscription player_subscribe(
        std::function<void(uint32_t, const WsPlayerState&)> cb) const
    {
        if (!WS_HOST_HAS(raw_, player_subscribe)) return Subscription::Failed(WS_ERR_UNSUPPORTED);
        if (!cb) return Subscription::Failed(WS_ERR_ARGUMENT);

        using Box = detail::CallbackBox<std::function<void(uint32_t, const WsPlayerState&)>>;
        auto* box = new Box(std::move(cb));
        auto trampoline = [](uint32_t reason, const WsPlayerState* st, void* ud) {
            auto* b = static_cast<Box*>(ud);
            detail::InvokeGuard guard(b);
            if (guard.active() && st) {
                b->fn(reason, *st);
            }
        };

        WsHandle handle = WS_INVALID_HANDLE;
        const uint32_t rc = raw_->player_subscribe(raw_, trampoline, box, &handle);
        if (rc != WS_OK) {
            box->release_owner();
            return Subscription::Failed(rc);
        }
        return Subscription(raw_, handle, box);
    }

    uint32_t weapon_get_state(WsWeaponState& out) const noexcept
    {
        if (!WS_HOST_HAS(raw_, weapon_get_state)) return WS_ERR_UNSUPPORTED;
        std::memset(&out, 0, sizeof(out));
        out.struct_size = sizeof(WsWeaponState);
        return raw_->weapon_get_state(raw_, &out);
    }

    std::optional<WsWeaponState> weapon_get_state() const noexcept
    {
        WsWeaponState out{};
        if (weapon_get_state(out) != WS_OK) return std::nullopt;
        return out;
    }

    uint32_t weapon_select_slot(uint32_t slot) const noexcept
    {
        if (!WS_HOST_HAS(raw_, weapon_select_slot)) return WS_ERR_UNSUPPORTED;
        return raw_->weapon_select_slot(raw_, slot);
    }

    uint32_t get_capabilities() const noexcept
    {
        if (!WS_HOST_HAS(raw_, get_capabilities)) return 0u;
        return raw_->get_capabilities(raw_);
    }

    bool has_capability(uint32_t mask) const noexcept
    {
        if (mask == 0u) return true;
        return (get_capabilities() & mask) == mask;
    }

private:
    const WsHostV1* raw_ = nullptr;
};

/// Контейнер подписок плагина + токен жизни для одноразовых фоновых задач и HTTP.
class Scope {
public:
    Scope()
        : alive_(std::make_shared<std::atomic<bool>>(true))
        , delayed_(std::make_shared<DelayedCancelList>())
    {}

    ~Scope()
    {
        reset();
    }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    Scope(Scope&& other) noexcept
        : alive_(std::move(other.alive_))
        , delayed_(std::move(other.delayed_))
        , subs_(std::move(other.subs_))
    {}

    Scope& operator=(Scope&& other) noexcept
    {
        if (this != &other) {
            reset();
            alive_ = std::move(other.alive_);
            delayed_ = std::move(other.delayed_);
            subs_ = std::move(other.subs_);
        }
        return *this;
    }

    void add(Subscription sub)
    {
        if (sub.active()) {
            subs_.push_back(std::move(sub));
        }
    }

    Scope& operator+=(Subscription sub)
    {
        add(std::move(sub));
        return *this;
    }

    size_t size() const noexcept { return subs_.size(); }
    bool empty() const noexcept { return subs_.empty(); }

    std::shared_ptr<std::atomic<bool>> alive_token() const noexcept { return alive_; }

    uint32_t task_post(const Host& host, std::function<void()> cb) const
    {
        return host.task_post(std::move(cb), alive_);
    }

    uint32_t task_post_delayed(const Host& host, uint32_t delay_ms, std::function<void()> cb) const
    {
        const WsHostV1* raw = host.raw();
        if (!WS_HOST_HAS(raw, task_post_delayed)) return WS_ERR_UNSUPPORTED;
        if (!cb) return WS_ERR_ARGUMENT;

        struct DelayedBox {
            std::function<void()> fn;
            std::shared_ptr<std::atomic<bool>> alive;
            std::shared_ptr<DelayedCancelList> delayed;
            std::shared_ptr<DelayedSlotBase> slot;
            bool is_alive() const noexcept
            {
                return !alive || alive->load(std::memory_order_acquire);
            }
        };

        auto slot = std::make_shared<DelayedSlotBase>();
        auto box = std::make_unique<DelayedBox>(DelayedBox{std::move(cb), alive_, delayed_, slot});
        auto trampoline = [](void* ud) {
            std::unique_ptr<DelayedBox> owned(static_cast<DelayedBox*>(ud));
            if (owned) {
                if (owned->delayed && owned->slot) {
                    std::lock_guard<std::mutex> lk(owned->delayed->mu);
                    owned->slot->done = true;
                    owned->slot->handle = WS_INVALID_HANDLE;
                    auto& vec = owned->delayed->handles;
                    for (size_t i = 0; i < vec.size(); ) {
                        if (vec[i].key == owned->slot.get()) {
                            vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
                        } else {
                            ++i;
                        }
                    }
                }
                if (owned->is_alive() && owned->fn) {
                    owned->fn();
                }
            }
        };

        const uint32_t rc = raw->task_post_delayed(raw, delay_ms, trampoline, box.get(), &slot->handle);
        if (rc == WS_OK) {
            box.release();
            if (delayed_) {
                std::lock_guard<std::mutex> lk(delayed_->mu);
                if (!slot->done && slot->handle != WS_INVALID_HANDLE) {
                    delayed_->handles.push_back({raw, slot.get(), slot});
                }
            }
        }
        return rc;
    }

    uint32_t task_post_main(const Host& host, std::function<void()> cb) const
    {
        return host.task_post_main(std::move(cb), alive_);
    }

    uint32_t http_request(const Host& host,
                          const HttpRequest& req,
                          std::function<void(const HttpResponse&)> cb) const
    {
        return host.http_request(req, std::move(cb), alive_);
    }

    uint32_t http_get(const Host& host,
                      std::string_view url,
                      std::function<void(const HttpResponse&)> cb,
                      uint32_t timeout_ms = 0u,
                      std::string_view headers = {}) const
    {
        return host.http_get(url, std::move(cb), timeout_ms, headers, alive_);
    }

    uint32_t http_post(const Host& host,
                       std::string_view url,
                       std::string_view body,
                       std::function<void(const HttpResponse&)> cb,
                       std::string_view headers = {},
                       uint32_t timeout_ms = 0u) const
    {
        return host.http_post(url, body, std::move(cb), headers, timeout_ms, alive_);
    }

    void reset() noexcept
    {
        if (alive_) {
            alive_->store(false, std::memory_order_release);
        }
        if (delayed_) {
            std::vector<std::pair<const WsHostV1*, WsHandle>> toCancel;
            {
                std::lock_guard<std::mutex> lk(delayed_->mu);
                for (auto& item : delayed_->handles) {
                    if (item.host && item.slot && !item.slot->done && item.slot->handle != WS_INVALID_HANDLE) {
                        toCancel.emplace_back(item.host, item.slot->handle);
                        item.slot->done = true;
                        item.slot->handle = WS_INVALID_HANDLE;
                    }
                }
                delayed_->handles.clear();
            }
            for (const auto& c : toCancel) {
                if (WS_HOST_HAS(c.first, unsubscribe)) {
                    c.first->unsubscribe(c.first, c.second);
                }
            }
        }
        while (!subs_.empty()) {
            subs_.pop_back();
        }
    }

    void rearm()
    {
        reset();
        alive_ = std::make_shared<std::atomic<bool>>(true);
        delayed_ = std::make_shared<DelayedCancelList>();
    }

private:
    struct DelayedSlotBase {
        WsHandle handle = WS_INVALID_HANDLE;
        bool done = false;
    };
    struct DelayedEntry {
        const WsHostV1* host = nullptr;
        const void* key = nullptr;
        std::shared_ptr<DelayedSlotBase> slot;
    };
    struct DelayedCancelList {
        std::mutex mu;
        std::vector<DelayedEntry> handles;
    };

    std::shared_ptr<std::atomic<bool>> alive_;
    std::shared_ptr<DelayedCancelList> delayed_;
    std::vector<Subscription> subs_;
};

} // namespace ws

#endif /* RH_WORKSHOP_SDK_HPP */
