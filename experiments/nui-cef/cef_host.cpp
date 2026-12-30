// CEF browser/renderer adapter for the Rust NUI helper. CEF setup/shutdown owner is bootstrap.
#include "cef_host.h"
#include "bgra.h"
#include "inspect_pointer.h"
#include "viewport.h"
#include <cstdio>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_parser.h"
#include "include/cef_permission_handler.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_handler.h"
#include "include/cef_resource_request_handler.h"
#include "include/cef_task.h"
#include "include/cef_v8.h"
#include "include/wrapper/cef_helpers.h"

namespace {
constexpr char kRoot[] = "http://nui.localhost/";
constexpr char kToRoot[] = "vimp.host-to-root";
constexpr char kFromRoot[] = "vimp.root-to-host";
constexpr size_t kMaxJson = 8u * 1024u * 1024u;
constexpr size_t kMaxPendingJson = 16u * 1024u * 1024u;
constexpr size_t kMaxRequest = 16u * 1024u * 1024u;
constexpr size_t kMaxResponse = 64u * 1024u * 1024u;
std::atomic<unsigned> pending_runtimes{0};

bool trusted(CefRefPtr<CefFrame> frame) {
    return frame && frame->IsMain() && frame->GetURL().ToString() == kRoot;
}
bool resource_document(CefRefPtr<CefFrame> frame) {
    if (!frame || frame->IsMain() || !trusted(frame->GetParent())) return false;
    CefURLParts url;
    if (!CefParseURL(frame->GetURL(), url)) return false;
    const auto host = CefString(&url.host).ToString();
    return CefString(&url.scheme).ToString() == "https" && CefString(&url.port).empty() &&
           CefString(&url.username).empty() && CefString(&url.password).empty() &&
           host.size() > 8 && host.compare(0, 8, "cfx-nui-") == 0 &&
           host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-", 8) == std::string::npos;
}
bool allowed_external(const CefString& target) {
    if (target.empty() || target.length() > 2048) return false;
    CefURLParts p;
    if (!CefParseURL(target, p)) return false;
    const auto scheme = CefString(&p.scheme).ToString();
    return scheme == "discord" || ((scheme == "http" || scheme == "https") &&
           !CefString(&p.host).empty() && CefString(&p.username).empty() &&
           CefString(&p.password).empty());
}
bool root_site(const CefString& u) {
    CefURLParts parts;
    if (!CefParseURL(u, parts)) return false;
    return CefString(&parts.scheme).ToString() == "http" &&
           CefString(&parts.host).ToString() == "nui.localhost";
}
bool own_url(const CefString& u) {
    CefURLParts parts;
    if (!CefParseURL(u, parts)) return false;
    const auto scheme = CefString(&parts.scheme).ToString();
    const auto host = CefString(&parts.host).ToString();
    if (!CefString(&parts.port).empty() || !CefString(&parts.username).empty() ||
        !CefString(&parts.password).empty()) return false;
    return (scheme == "http" && (host == "nui.localhost" || host == "personal.localhost")) ||
           (scheme == "https" && host.size() > 8 && host.compare(0, 8, "cfx-nui-") == 0);
}

class FunctionTask final : public CefTask {
public:
    explicit FunctionTask(std::function<void()> task) : task_(std::move(task)) {}
    void Execute() override { task_(); }
private:
    std::function<void()> task_;
    IMPLEMENT_REFCOUNTING(FunctionTask);
};
bool ui(std::function<void()> f) {
    return CefPostTask(TID_UI, new FunctionTask(std::move(f)));
}
bool ui_later(std::function<void()> f, int64_t ms) {
    return CefPostDelayedTask(TID_UI, new FunctionTask(std::move(f)), ms);
}

// Renderer native binding. Neither untrusted iframes nor their navigation targets see this.
class RootMessage final : public CefV8Handler {
public:
    explicit RootMessage(CefRefPtr<CefFrame> frame) : frame_(frame) {}
    bool Execute(const CefString&, CefRefPtr<CefV8Value>,
                 const CefV8ValueList& args, CefRefPtr<CefV8Value>& ret, CefString&) override {
        if (!trusted(frame_) || args.size() != 1 || !args[0]->IsString()) return false;
        const auto data = args[0]->GetStringValue();
        if (data.length() > kMaxJson || data.ToString().size() > kMaxJson) return false;
        auto msg = CefProcessMessage::Create(kFromRoot);
        msg->GetArgumentList()->SetString(0, data);
        frame_->SendProcessMessage(PID_BROWSER, msg);
        ret = CefV8Value::CreateBool(true);
        return true;
    }
private:
    CefRefPtr<CefFrame> frame_;
    IMPLEMENT_REFCOUNTING(RootMessage);
};

class App final : public CefApp, public CefRenderProcessHandler {
public:
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }
    void OnBeforeCommandLineProcessing(const CefString& type, CefRefPtr<CefCommandLine> line) override {
        if (!type.empty()) return;
        // A page's sound starts without a click (nobody can click a page before it asks for the focus), and a page
        // drawn while the game is in front is not slowed down as a hidden one would be (WebView2 gets the same).
        line->AppendSwitchWithValue("autoplay-policy", "no-user-gesture-required");
        line->AppendSwitch("disable-renderer-backgrounding");
        line->AppendSwitch("disable-background-timer-throttling");
        // Chromium's fake microphone and webcam for cli/tests/nui_media.rs (`vimp nui ... --fake-media`).
        if (std::wstring(GetCommandLineW()).find(L" --fake-media") != std::wstring::npos)
            line->AppendSwitch("use-fake-device-for-media-stream");
    }
    void OnContextCreated(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                          CefRefPtr<CefV8Context> context) override {
        if (!trusted(frame)) return;
        auto global = context->GetGlobal();
        global->SetValue("__vimpCefPost", CefV8Value::CreateFunction("__vimpCefPost", new RootMessage(frame)),
                         V8_PROPERTY_ATTRIBUTE_DONTENUM);
        CefRefPtr<CefV8Value> result;
        CefRefPtr<CefV8Exception> error;
        context->Eval(R"JS((() => {
          const post = globalThis.__vimpCefPost;
          delete globalThis.__vimpCefPost;
          const send = value => post(typeof value === 'string' ? value : JSON.stringify(value));
          const webview = new EventTarget();
          webview.postMessage = send;
          (globalThis.chrome ??= {}).webview = webview;
          globalThis.ipc ??= { postMessage: send };
          Object.defineProperty(globalThis, '__vimpCefDeliver', { value: raw => {
            let data = JSON.parse(raw);
            if (data?.__vimpNativeRaw === 1 &&
                typeof data.primary === 'string' && typeof data.fallback === 'string') {
              try { data = JSON.parse(data.primary); }
              catch (_) { data = JSON.parse(data.fallback); }
            }
            webview.dispatchEvent(new MessageEvent('message', { data }));
          }});
        })())JS", kRoot, 1, result, error);
    }
    bool OnProcessMessageReceived(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                                  CefProcessId source, CefRefPtr<CefProcessMessage> msg) override {
        if (source != PID_BROWSER || msg->GetName() != kToRoot || !trusted(frame)) return false;
        auto context = frame->GetV8Context();
        if (!context || !context->Enter()) return false;
        auto fn = context->GetGlobal()->GetValue("__vimpCefDeliver");
        if (fn && fn->IsFunction()) {
            const auto data = msg->GetArgumentList()->GetString(0);
            fn->ExecuteFunction(nullptr, {CefV8Value::CreateString(data)});
        }
        context->Exit();
        return true;
    }
private:
    IMPLEMENT_REFCOUNTING(App);
};

struct Runtime;
class Client;
struct Runtime {
    explicit Runtime(const VimpCefHostOptionsV1& options)
        : opt(options), width(options.width_dip), height(options.height_dip), scale(options.scale) {}
    bool active_locked() const { return active; }
    void deactivate() {
        std::unique_lock<std::shared_mutex> lock(callback_mu);
        active = false;
    }
    void state(int event) {
        std::shared_lock<std::shared_mutex> lock(callback_mu);
        if (active && opt.callbacks.state) opt.callbacks.state(opt.callbacks.user, event);
    }
    void finish() {
        deactivate();
        {
            std::lock_guard<std::mutex> lock(close_mu);
            if (finished) return;
            finished = true;
            pending_runtimes.fetch_sub(1);
        }
        close_cv.notify_all();
    }
    const VimpCefHostOptionsV1 opt;
    vimp::nui::BgraRect popupRect{};     // shared-texture mode: where the popup goes (UI thread)
    bool popupShown = false;
    std::shared_mutex callback_mu;       // Rust callback barrier, never held while waiting for CEF
    bool active = true;
    std::atomic<size_t> pending_json{0};
    std::mutex close_mu;
    std::condition_variable close_cv;
    bool finished = false;
    // UI thread only, except immutable options.
    CefRefPtr<CefBrowser> browser;
    bool devtools_open = false, following = false;
    uint32_t game_pid = 0;
    InspectPointer pointer;
    int pointer_x = 0, pointer_y = 0;
    int width, height;
    float scale;
    bool close_when_ready = false, created = false, hidden = false, focused = false;
    std::set<int> open;
    vimp::nui::BgraStaging bgra;
};

class Resource final : public CefResourceHandler {
public:
    explicit Resource(std::shared_ptr<Runtime> r) : runtime_(std::move(r)) {}
    bool Open(CefRefPtr<CefRequest> req, bool& immediate, CefRefPtr<CefCallback> callback) override {
        immediate = true;
        std::vector<uint8_t> incoming;
        if (auto post = req->GetPostData()) {
            CefPostData::ElementVector parts;
            post->GetElements(parts);
            for (const auto& part : parts) {
                if (part->GetType() != PDE_TYPE_BYTES || part->GetBytesCount() > kMaxRequest - incoming.size()) {
                    status_ = 413;
                    reason_ = "Payload Too Large";
                    return true;
                }
                const auto offset = incoming.size();
                incoming.resize(offset + part->GetBytesCount());
                if (incoming.size() != offset) part->GetBytes(incoming.size() - offset, incoming.data() + offset);
            }
        }
        const auto url = req->GetURL().ToString();
        const auto method = req->GetMethod().ToString();
        const auto origin = req->GetHeaderByName("Origin").ToString();
        const auto range = req->GetHeaderByName("Range").ToString();
        std::string all_headers;
        CefRequest::HeaderMap map;
        req->GetHeaderMap(map);
        for (const auto& [name, value] : map) {
            const auto line = name.ToString() + ": " + value.ToString();
            if (line.find_first_of("\r\n") == std::string::npos && all_headers.size() + line.size() < 64u * 1024u)
                all_headers += line + "\r\n";
        }
        {
            std::lock_guard<std::mutex> l(mu_);
            callback_ = callback;
            keep_ = this;  // Rust may answer later, from another thread (a raw NUI callback): until then
        }
        const auto& cb = runtime_->opt.callbacks;
        {
            std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
            if (runtime_->active_locked() && cb.request && own_url(req->GetURL())) {
                cb.request(cb.user, url.c_str(), method.c_str(), origin.c_str(), range.c_str(),
                           incoming.data(), incoming.size(), all_headers.c_str(), &Reply, this);
            } else {
                Reply(this, 404, "Not Found", "", nullptr, 0);
            }
        }
        std::lock_guard<std::mutex> l(mu_);
        if (url == kRoot) headers_.emplace("Content-Security-Policy", "frame-ancestors 'none'");
        if (replied_) return true;
        deferred_ = true;
        immediate = false;  // CEF waits for callback_->Continue() (Reply)
        return true;
    }
    void GetResponseHeaders(CefRefPtr<CefResponse> res, int64_t& len, CefString&) override {
        res->SetStatus(status_);
        res->SetStatusText(reason_);
        if (!mime_.empty()) res->SetMimeType(mime_);
        if (!charset_.empty()) res->SetCharset(charset_);
        res->SetHeaderMap(headers_);
        len = static_cast<int64_t>(data_.size() - offset_);
    }
    bool Read(void* out, int wanted, int& read, CefRefPtr<CefResourceReadCallback>) override {
        read = 0;
        if (wanted <= 0 || offset_ >= data_.size()) return false;
        size_t n = std::min(static_cast<size_t>(wanted), data_.size() - offset_);
        std::memcpy(out, data_.data() + offset_, n);
        offset_ += n;
        read = static_cast<int>(n);
        return true;
    }
    bool Skip(int64_t amount, int64_t& skipped, CefRefPtr<CefResourceSkipCallback>) override {
        skipped = 0;
        // CEF's stream loader asks for the Range's initial offset before it
        // reads our HTTP headers. Rust already slices status 206 responses;
        // acknowledge that exact offset without discarding any returned bytes.
        if (!range_ack_ && amount > 0 &&
            ((status_ == 206 && amount == range_start_) || status_ == 416)) {
            range_ack_ = true;
            skipped = amount;
            return true;
        }
        if (amount < 0 || static_cast<uint64_t>(amount) > data_.size() - offset_) {
            skipped = -2;
            return false;
        }
        offset_ += static_cast<size_t>(amount);
        skipped = amount;
        return true;
    }
    void Cancel() override {
        std::lock_guard<std::mutex> l(mu_);
        canceled_ = true;
    }
private:
    // Exactly once per Open, on any thread: during the request call, or later for a deferred one.
    static void Reply(void* context, int status, const char* reason, const char* headers,
                      const uint8_t* data, size_t size) {
        auto& r = *static_cast<Resource*>(context);
        CefRefPtr<Resource> hold;
        CefRefPtr<CefCallback> resume;
        {
            std::lock_guard<std::mutex> l(r.mu_);
            if (r.replied_) return;
            r.replied_ = true;
            r.Fill(status, reason, headers, data, size);
            hold = std::move(r.keep_);
            if (r.deferred_ && !r.canceled_) resume = r.callback_;
            r.callback_ = nullptr;
        }
        if (resume) resume->Continue();
    }
    void Fill(int status, const char* reason, const char* headers, const uint8_t* data, size_t size) {
        auto& r = *this;
        if (status < 100 || status > 599 || size > kMaxResponse || (!data && size)) return;
        r.status_ = status;
        r.reason_ = reason ? reason : "";
        if (size) r.data_.assign(data, data + size);
        const std::string all = headers ? headers : "";
        if (all.size() > 64u * 1024u) return;
        size_t start = 0;
        while (start < all.size()) {
            const auto end = all.find("\r\n", start);
            const auto line = all.substr(start, end - start);
            const auto colon = line.find(':');
            if (colon != std::string::npos && colon > 0 && line.find_first_of("\r\n") == std::string::npos) {
                const auto name = line.substr(0, colon);
                const auto value = line.find_first_not_of(" \t", colon + 1);
                const auto text = value == std::string::npos ? "" : line.substr(value);
                r.headers_.emplace(name, text);
                auto lower = [](std::string s) {
                    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return s;
                };
                const auto canonical = lower(name);
                if (canonical == "content-range" && text.compare(0, 6, "bytes ") == 0) {
                    const auto dash = text.find('-', 6);
                    if (dash != std::string::npos) {
                        int64_t start_pos = -1;
                        const auto result = std::from_chars(text.data() + 6, text.data() + dash, start_pos);
                        if (result.ec == std::errc{} && result.ptr == text.data() + dash && start_pos >= 0) {
                            r.range_start_ = start_pos;
                        }
                    }
                }
                if (canonical == "content-type") {
                    r.mime_ = text.substr(0, text.find(';'));
                    const auto last = r.mime_.find_last_not_of(" \t");
                    if (last == std::string::npos) r.mime_.clear();
                    else r.mime_.resize(last + 1);
                    const auto charset = lower(text).find("charset=");
                    if (charset != std::string::npos) {
                        const auto begin = charset + 8;
                        const auto end_charset = text.find(';', begin);
                        const auto encoding = text.substr(begin, end_charset - begin);
                        const auto left = encoding.find_first_not_of(" \t\"");
                        if (left != std::string::npos) {
                            const auto right = encoding.find_last_not_of(" \t\"");
                            r.charset_ = encoding.substr(left, right - left + 1);
                        }
                    }
                }
            }
            if (end == std::string::npos) break;
            start = end + 2;
        }
    }
    std::shared_ptr<Runtime> runtime_;
    int status_ = 404;
    std::string reason_ = "Not Found", mime_, charset_;
    CefResponse::HeaderMap headers_;
    std::vector<uint8_t> data_;
    size_t offset_ = 0;
    int64_t range_start_ = -1;
    bool range_ack_ = false, replied_ = false, deferred_ = false, canceled_ = false;
    std::mutex mu_;                    // Reply may come from another thread
    CefRefPtr<CefCallback> callback_;  // continues a deferred request
    CefRefPtr<Resource> keep_;         // alive until Rust replies
    IMPLEMENT_REFCOUNTING(Resource);
};

void Input(const std::shared_ptr<Runtime>& r, const VimpCefInputV1& event);

// While DevTools is open: Windows' cursor over the game's window, given to the pages (inspect_pointer.h).
void FollowPointer(const std::shared_ptr<Runtime>& r) {
    if (!r->devtools_open || !r->browser || r->close_when_ready) {
        r->following = false;
        if (r->browser && !r->close_when_ready)
            if (const auto frame = r->browser->GetMainFrame()) frame->ExecuteJavaScript("__vimpInspect(-1,-1)", "", 0);
        return;
    }
    ui_later([r] { FollowPointer(r); }, 16);
    const auto old_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto of_game = [&](HWND window) {
        DWORD pid = 0;
        if (window) GetWindowThreadProcessId(window, &pid);
        return pid && pid == r->game_pid;
    };
    POINT at{};
    RECT client{};
    InspectPointer::In in;
    if (GetCursorPos(&at)) {
        const HWND window = GetAncestor(WindowFromPoint(at), GA_ROOT);
        in.over = of_game(window) && ScreenToClient(window, &at) && GetClientRect(window, &client) && PtInRect(&client, at);
    }
    in.front = of_game(GetForegroundWindow());
    const SHORT left = GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON);
    in.left = (left & 0x8001) != 0;  // down now, or pressed and let go since the last look
    SetThreadDpiAwarenessContext(old_dpi);

    const auto out = r->pointer.step(in);
    VimpCefInputV1 event{};
    if (in.over) {
        r->pointer_x = static_cast<int>(static_cast<int64_t>(at.x) * r->width / client.right);
        r->pointer_y = static_cast<int>(static_cast<int64_t>(at.y) * r->height / client.bottom);
    }
    event.x = r->pointer_x;
    event.y = r->pointer_y;
    const auto send = [&](int kind, uint32_t modifiers) {
        event.kind = kind;
        event.modifiers = modifiers;
        event.b = 1;
        Input(r, event);
    };
    // The page at that point must take the mouse: without the game's focus none does (__vimpInspect in cli/src/nui.rs).
    if ((out.move || out.leave) && r->width > 0 && r->height > 0) {
        char call[96];
        std::snprintf(call, sizeof call, "__vimpInspect(%.5f,%.5f)", out.leave ? -1.0 : double(event.x) / r->width,
                      out.leave ? -1.0 : double(event.y) / r->height);
        if (const auto frame = r->browser->GetMainFrame()) frame->ExecuteJavaScript(call, "", 0);
    }
    // Shift: the picker also takes elements with `pointer-events: none`, as most of a HUD is.
    if (out.move) send(VIMP_CEF_MOUSE_MOVE, VIMP_CEF_SHIFT);
    if (out.down) send(VIMP_CEF_MOUSE_DOWN, VIMP_CEF_LEFT | VIMP_CEF_SHIFT);
    if (out.up) send(VIMP_CEF_MOUSE_UP, VIMP_CEF_SHIFT);
    if (out.leave) send(VIMP_CEF_MOUSE_LEAVE, 0);
}

class DevToolsClient final : public CefClient, public CefLifeSpanHandler {
public:
    explicit DevToolsClient(std::shared_ptr<Runtime> r) : runtime_(std::move(r)) {}
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
        runtime_->open.insert(browser->GetIdentifier());
        if (runtime_->close_when_ready) {
            browser->GetHost()->CloseBrowser(true);
            return;
        }
        runtime_->devtools_open = true;
        if (!runtime_->following) {
            runtime_->following = true;
            runtime_->pointer = {};
            FollowPointer(runtime_);
        }
    }
    void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
        runtime_->open.erase(browser->GetIdentifier());
        runtime_->devtools_open = false;
        if (runtime_->open.empty() && !runtime_->browser) runtime_->finish();
    }
private:
    std::shared_ptr<Runtime> runtime_;
    IMPLEMENT_REFCOUNTING(DevToolsClient);
};

class Client final : public CefClient, public CefLifeSpanHandler, public CefRenderHandler,
                     public CefRequestHandler, public CefResourceRequestHandler, public CefDisplayHandler,
                     public CefLoadHandler, public CefContextMenuHandler, public CefPermissionHandler {
public:
    explicit Client(std::shared_ptr<Runtime> runtime) : runtime_(std::move(runtime)) {}
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
    CefRefPtr<CefPermissionHandler> GetPermissionHandler() override { return this; }

    // The microphone and the webcam: only a resource's own iframe may ask, and Rust asks the player
    // (cli/src/nui_media.rs). The screen and every other permission prompt are refused.
    bool OnRequestMediaAccessPermission(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, const CefString& origin,
                                        uint32_t wanted, CefRefPtr<CefMediaAccessCallback> callback) override {
        constexpr uint32_t devices = CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE | CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE;
        if (!wanted || (wanted & ~devices) || !resource_document(frame)) {
            callback->Cancel();
            return true;
        }
        const auto name = frame->GetName().ToString(), from = origin.ToString();
        auto* pending = new MediaPending{callback, wanted};
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        if (runtime_->active_locked() && runtime_->opt.media) {
            runtime_->opt.media(runtime_->opt.callbacks.user, name.c_str(), from.c_str(), wanted, &MediaAnswer, pending);
        } else {
            MediaAnswer(pending, 0);
        }
        return true;
    }
    bool OnShowPermissionPrompt(CefRefPtr<CefBrowser>, uint64_t, const CefString&, uint32_t,
                                CefRefPtr<CefPermissionPromptCallback> callback) override {
        callback->Continue(CEF_PERMISSION_RESULT_DENY);
        return true;
    }
    void OnBeforeContextMenu(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                             CefRefPtr<CefContextMenuParams>, CefRefPtr<CefMenuModel> model) override {
        model->Clear();  // no alternate Inspect Element entry around game console policy
    }

    void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
        runtime_->open.insert(b->GetIdentifier());
        if (!runtime_->created) {
            runtime_->created = true;
            runtime_->browser = b;
            if (runtime_->close_when_ready) {
                b->GetHost()->CloseBrowser(true);
                return;
            }
            if (runtime_->hidden) b->GetHost()->WasHidden(true);
            if (runtime_->focused) b->GetHost()->SetFocus(true);
            runtime_->state(1);
        } else if (runtime_->close_when_ready) {
            b->GetHost()->CloseBrowser(true);
        }
    }
    void OnBeforeClose(CefRefPtr<CefBrowser> b) override {
        runtime_->open.erase(b->GetIdentifier());
        if (runtime_->browser && b->IsSame(runtime_->browser)) runtime_->browser = nullptr;
        if (runtime_->open.empty()) runtime_->finish();
    }
    bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, int,
                       const CefString& target, const CefString&, CefLifeSpanHandler::WindowOpenDisposition, bool gesture,
                       const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
                       CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) override {
        ForwardExternal(frame, target, gesture);
        return true;  // CEF never opens its own resource web popup.
    }
    bool OnOpenURLFromTab(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                          const CefString& target, CefRequestHandler::WindowOpenDisposition, bool gesture) override {
        return ForwardExternal(frame, target, gesture);
    }
    bool OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefRequest> req, bool gesture, bool redirected) override {
        // Do not let a resource run in the trusted root origin, even via a
        // legacy fallback URL or redirect. cfx/personal pages have separate origins.
        if (frame->IsMain()) return req->GetURL().ToString() != kRoot;
        if (root_site(req->GetURL())) return true;
        if (gesture && !redirected && resource_document(frame) && !own_url(req->GetURL())) {
            ForwardExternal(frame, req->GetURL(), true);
            return true;
        }
        return false;
    }
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
        CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> req, bool, bool,
        const CefString&, bool& disable_default_handling) override {
        if (!own_url(req->GetURL())) return nullptr;
        disable_default_handling = true;
        return this;
    }
    CefRefPtr<CefResourceHandler> GetResourceHandler(
        CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>) override {
        return new Resource(runtime_);
    }

    void OnRenderProcessTerminated(CefRefPtr<CefBrowser> b, TerminationStatus,
                                   int, const CefString&) override {
        if (runtime_->browser && b->IsSame(runtime_->browser)) runtime_->state(-2);
    }
    void OnLoadEnd(CefRefPtr<CefBrowser> b, CefRefPtr<CefFrame> f, int status) override {
        if (runtime_->browser && b->IsSame(runtime_->browser) && trusted(f)) {
            runtime_->state(status >= 200 && status < 400 ? 2 : -1);
        }
    }
    bool OnConsoleMessage(CefRefPtr<CefBrowser> b, cef_log_severity_t level, const CefString& msg,
                          const CefString&, int) override {
        if (!runtime_->browser || !b->IsSame(runtime_->browser)) return false;
        const std::string text = msg.ToString().substr(0, 4096);
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        const auto& cb = runtime_->opt.callbacks;
        if (runtime_->active_locked() && cb.log) cb.log(cb.user, static_cast<int>(level), text.c_str());
        return false; // keep Chromium/DevTools console handling intact
    }
    bool OnProcessMessageReceived(CefRefPtr<CefBrowser> b, CefRefPtr<CefFrame> f,
                                  CefProcessId source, CefRefPtr<CefProcessMessage> msg) override {
        if (source != PID_RENDERER || msg->GetName() != kFromRoot || !trusted(f) ||
            !runtime_->browser || !b->IsSame(runtime_->browser)) return false;
        const auto data = msg->GetArgumentList()->GetString(0).ToString();
        if (data.size() > kMaxJson) return true;
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        const auto& cb = runtime_->opt.callbacks;
        if (runtime_->active_locked() && cb.message) cb.message(cb.user, data.data(), data.size());
        return true;
    }
    void GetViewRect(CefRefPtr<CefBrowser>, CefRect& r) override {
        r = CefRect(0, 0, runtime_->width, runtime_->height);
    }
    bool GetScreenInfo(CefRefPtr<CefBrowser>, CefScreenInfo& info) override {
        info.device_scale_factor = runtime_->scale;
        info.rect = info.available_rect = CefRect(0, 0, runtime_->width, runtime_->height);
        return true;
    }
    bool GetScreenPoint(CefRefPtr<CefBrowser>, int view_x, int view_y,
                        int& screen_x, int& screen_y) override {
        POINT p{static_cast<LONG>(std::lround(view_x * runtime_->scale)),
                static_cast<LONG>(std::lround(view_y * runtime_->scale))};
        const auto hwnd = static_cast<HWND>(runtime_->opt.parent_hwnd);
        if (hwnd && !ClientToScreen(hwnd, &p)) return false;
        screen_x = static_cast<int>(p.x);
        screen_y = static_cast<int>(p.y);
        return true;
    }
    void OnPopupShow(CefRefPtr<CefBrowser>, bool show) override {
        if (runtime_->opt.shared_texture) {
            runtime_->popupShown = show;
            Accelerated(nullptr, 2, 0, 0);
            return;
        }
        if (runtime_->bgra.set_popup_visible(show)) Publish();
    }
    void OnPopupSize(CefRefPtr<CefBrowser>, const CefRect& rect) override {
        // CEF gives popup bounds in DIPs but gives paint pixels in device pixels.
        const auto d = [&](int x) { return static_cast<int>(std::lround(x * runtime_->scale)); };
        const vimp::nui::BgraRect px{d(rect.x), d(rect.y), d(rect.x + rect.width) - d(rect.x), d(rect.y + rect.height) - d(rect.y)};
        if (runtime_->opt.shared_texture) {
            runtime_->popupRect = px;
            Accelerated(nullptr, 2, 0, 0);
            return;
        }
        if (runtime_->bgra.set_popup_bounds(px)) Publish();
    }
    void OnAcceleratedPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&,
                            const CefAcceleratedPaintInfo& info) override {
        if (!runtime_->opt.shared_texture || !info.shared_texture_handle) return;
        Accelerated(info.shared_texture_handle, type == PET_VIEW ? 0 : 1, 0, 0);
    }
    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&,
                 const void* data, int width, int height) override {
        auto& bgra = runtime_->bgra;
        const bool changed = type == PET_VIEW ? bgra.set_view(data, width, height) :
            type == PET_POPUP && bgra.set_popup(data, width, height);
        if (changed) Publish();
    }
private:
    struct MediaPending {
        CefRefPtr<CefMediaAccessCallback> callback;
        uint32_t wanted;
    };
    // Exactly once per request, on any thread.
    static void MediaAnswer(void* context, uint32_t allowed) {
        std::unique_ptr<MediaPending> p(static_cast<MediaPending*>(context));
        const auto callback = p->callback;
        const uint32_t grant = allowed & p->wanted;
        ui([callback, grant] {
            if (grant) callback->Continue(grant);
            else callback->Cancel();
        });
    }
    bool ForwardExternal(CefRefPtr<CefFrame> frame, const CefString& target, bool gesture) {
        if (!gesture || !resource_document(frame) || own_url(target) || !allowed_external(target)) return false;
        auto dict = CefDictionaryValue::Create();
        dict->SetString("t", "open_url");
        dict->SetString("url", target);
        auto payload = CefValue::Create();
        payload->SetDictionary(dict);
        const auto json = CefWriteJSON(payload, JSON_WRITER_DEFAULT).ToString();
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        const auto& cb = runtime_->opt.callbacks;
        if (runtime_->active_locked() && cb.message && !json.empty()) {
            // Host keeps its existing scheme validation and one-per-second Windows launch limit.
            cb.message(cb.user, json.data(), json.size());
        }
        return true; // cancel browser navigation even if Rust declines the launch
    }
    // The texture's size is the launcher's to read (it opens it); width/height are only a hint here.
    void Accelerated(void* handle, int kind, int w, int h) {
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        const auto& cb = runtime_->opt;
        const vimp::nui::BgraRect& p = runtime_->popupRect;
        if (runtime_->active_locked() && cb.accelerated && !runtime_->hidden)
            cb.accelerated(cb.callbacks.user, handle, kind, w, h, p.x, p.y, p.width, p.height, runtime_->popupShown ? 1 : 0);
    }
    void Publish() {
        const auto& bgra = runtime_->bgra;
        std::shared_lock<std::shared_mutex> lock(runtime_->callback_mu);
        const auto& cb = runtime_->opt.callbacks;
        if (runtime_->active_locked() && cb.paint && !bgra.pixels().empty() && !runtime_->hidden) {
            cb.paint(cb.user, bgra.pixels().data(), bgra.width(), bgra.height());
        }
    }
    std::shared_ptr<Runtime> runtime_;
    IMPLEMENT_REFCOUNTING(Client);
};

void Start(const std::shared_ptr<Runtime>& r) {
    CefWindowInfo info;
    info.SetAsWindowless(static_cast<HWND>(r->opt.parent_hwnd));
    info.shared_texture_enabled = r->opt.shared_texture ? 1 : 0;
    CefBrowserSettings settings;
    settings.windowless_frame_rate = std::clamp(r->opt.frame_rate, 1, 240);
    settings.background_color = 0;
    if (!CefBrowserHost::CreateBrowser(info, new Client(r), kRoot, settings, nullptr, nullptr)) {
        r->state(-1);
        r->finish();
    }
}

void Input(const std::shared_ptr<Runtime>& r, const VimpCefInputV1& event) {
    if (!r->browser || r->hidden || r->close_when_ready) return;
    auto host = r->browser->GetHost();
    if (event.kind <= VIMP_CEF_MOUSE_WHEEL) {
        CefMouseEvent mouse;
        mouse.x = event.x;
        mouse.y = event.y;
        mouse.modifiers = event.modifiers;
        if (event.kind == VIMP_CEF_MOUSE_MOVE || event.kind == VIMP_CEF_MOUSE_LEAVE)
            host->SendMouseMoveEvent(mouse, event.kind == VIMP_CEF_MOUSE_LEAVE);
        else if (event.kind == VIMP_CEF_MOUSE_WHEEL)
            host->SendMouseWheelEvent(mouse, event.a, event.b);
        else
            host->SendMouseClickEvent(mouse, static_cast<cef_mouse_button_type_t>(event.a),
                                      event.kind == VIMP_CEF_MOUSE_UP, std::clamp(event.b, 1, 3));
        return;
    }
    CefKeyEvent key;
    key.type = event.kind == VIMP_CEF_KEY_CHAR ? KEYEVENT_CHAR :
        event.kind == VIMP_CEF_KEY_DOWN ? KEYEVENT_RAWKEYDOWN : KEYEVENT_KEYUP;
    key.windows_key_code = event.a;
    // event.b is the key's WM_KEYDOWN lParam. Chromium makes KeyboardEvent.code from native_key_code read as a scan code
    // (0xE0xx when extended): handed the whole lParam, every key's code was "" in the page.
    key.native_key_code = event.kind == VIMP_CEF_KEY_CHAR ? event.b
        : static_cast<int>(((static_cast<uint32_t>(event.b) >> 16) & 0xFF) | ((static_cast<uint32_t>(event.b) >> 24) & 1 ? 0xE000u : 0u));
    key.modifiers = event.modifiers;
    key.is_system_key = event.system_key != 0;
    if (event.kind == VIMP_CEF_KEY_CHAR) key.character = key.unmodified_character = static_cast<char16_t>(event.a);
    host->SendKeyEvent(key);
}
}  // namespace

struct VimpCefHost {
    std::shared_ptr<Runtime> runtime;
};
namespace {
VimpCefHost* create(const VimpCefHostOptionsV1* options) {
    if (!options || !options->callbacks.request ||
        !vimp::nui::viewport_ok(options->width_dip, options->height_dip, options->scale))
        return nullptr;
    auto r = std::make_shared<Runtime>(*options);
    auto handle = std::make_unique<VimpCefHost>(VimpCefHost{r});
    pending_runtimes.fetch_add(1);
    if (!ui([r] { Start(r); })) {
        pending_runtimes.fetch_sub(1);
        return nullptr;
    }
    return handle.release();
}
int post_json(VimpCefHost* h, const char* data, size_t size) {
    if (!h || !data || !size || size > kMaxJson) return 0;
    auto r = h->runtime;
    if (r->pending_json.fetch_add(size) > kMaxPendingJson - size) {
        r->pending_json.fetch_sub(size);
        return 0;
    }
    const bool posted = ui([r, json = std::string(data, size)] {
        r->pending_json.fetch_sub(json.size());
        if (!r->browser || r->close_when_ready) return;
        auto frame = r->browser->GetMainFrame();
        if (!trusted(frame)) return;
        auto msg = CefProcessMessage::Create(kToRoot);
        msg->GetArgumentList()->SetString(0, json);
        frame->SendProcessMessage(PID_RENDERER, msg);
    });
    if (!posted) r->pending_json.fetch_sub(size);
    return posted;
}
int resize(VimpCefHost* h, int w, int height, float scale) {
    if (!h || !vimp::nui::viewport_ok(w, height, scale)) return 0;
    return ui([r = h->runtime, w, height, scale] {
        if (r->width == w && r->height == height && r->scale == scale) return;
        r->width = w;
        r->height = height;
        const bool display = r->scale != scale;
        r->scale = scale;
        r->bgra.set_popup_visible(false);
        if (r->browser) {
            auto host = r->browser->GetHost();
            if (display) host->NotifyScreenInfoChanged();
            host->WasResized();
        }
    });
}
int hidden(VimpCefHost* h, int value) {
    return h && ui([r = h->runtime, value] {
        if (r->hidden == (value != 0)) return;
        r->hidden = value != 0;
        if (r->browser) r->browser->GetHost()->WasHidden(r->hidden);
    });
}
int focus(VimpCefHost* h, int value) {
    return h && ui([r = h->runtime, value] {
        if (r->focused == (value != 0)) return;
        r->focused = value != 0;
        if (r->browser) r->browser->GetHost()->SetFocus(r->focused);
    });
}
int input(VimpCefHost* h, const VimpCefInputV1* event) {
    if (!h || !event || event->kind < VIMP_CEF_MOUSE_MOVE || event->kind > VIMP_CEF_KEY_CHAR) return 0;
    if ((event->kind == VIMP_CEF_MOUSE_DOWN || event->kind == VIMP_CEF_MOUSE_UP) &&
        (event->a < 0 || event->a > 2)) return 0;
    return ui([r = h->runtime, input = *event] { Input(r, input); });
}
int devtools(VimpCefHost* h) {
    return h && h->runtime->opt.allow_devtools && ui([r = h->runtime] {
        if (!r->browser || r->close_when_ready) return;
        CefWindowInfo info;
        info.SetAsPopup(nullptr, "VI:MP NUI DevTools");
        info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
        auto host = r->browser->GetHost();
        host->ShowDevTools(info, new DevToolsClient(r), CefBrowserSettings{}, CefPoint{});
    });
}
int game(VimpCefHost* h, uint32_t pid) {
    return h && ui([r = h->runtime, pid] { r->game_pid = pid; });
}
int close(VimpCefHost* h) {
    if (!h || CefCurrentlyOn(TID_UI)) return 0;
    auto r = h->runtime;
    r->deactivate();
    std::unique_lock<std::mutex> lock(r->close_mu);
    if (!r->finished) {
        ui([r] {
            r->close_when_ready = true;
            if (r->browser) {
                auto host = r->browser->GetHost();
                host->CloseDevTools();
                host->CloseBrowser(true);
            }
        });
        if (!r->close_cv.wait_for(lock, std::chrono::seconds(10), [&] { return r->finished; })) return 0;
    }
    lock.unlock();
    delete h;
    return 1;
}
}  // namespace

CefRefPtr<CefApp> VimpCefApp() { return new App(); }
const VimpCefApiV1* VimpCefApi() {
    static const VimpCefApiV1 api{VIMP_CEF_ABI_V1, sizeof(VimpCefApiV1),
                                 create, post_json, resize, hidden, focus, input, devtools, close, game};
    return &api;
}

bool VimpCefAllBrowsersClosed() { return pending_runtimes.load() == 0; }
