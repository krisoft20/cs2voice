#include "pch.h"

#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>
#include <wrl.h>

#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include "bridge/bridge.h"
#include "dbg.h"
#include "json/json.h"
#include "media/clips.h"
#include "platform/compose.h"
#include "platform/files.h"
#include "platform/net.h"
#include "text.h"
#include "web/web.h"

using Microsoft::WRL::Callback;

namespace web {
    const wchar_t* HOST = L"cs2voice.example";
    const wchar_t* MAPS_HOST = L"cs2voice-maps.example";
    const wchar_t* AVATARS_HOST = L"cs2voice-avatars.example";
    const wchar_t* CLIPS_HOST = L"cs2voice-clips.example";
    const long long CLIP_SLICE = 4 << 20;

    HWND g_hwnd = nullptr;
    ICoreWebView2Environment* g_env = nullptr;
    ICoreWebView2Controller* g_ctl = nullptr;
    ICoreWebView2CompositionController* g_comp = nullptr;
    ICoreWebView2CompositionController4* g_comp4 = nullptr;
    HCURSOR g_cursor = nullptr;
    bool g_tracking = false;
    ICoreWebView2* g_view = nullptr;
    std::map<std::wstring, int> g_files;
    std::wstring g_dev_url;
    std::wstring g_data_dir;
    std::vector<std::string> g_pending;
    std::wstring g_shot;
    std::wstring g_page;
    const UINT_PTR SHOT_TIMER = 1;
    UINT g_shot_delay = 6000;

    struct fetch_t {
        std::wstring url;
        page_fn_t done;
        std::string js;
    };

    const UINT_PTR FETCH_TIMER = 2;
    const UINT_PTR IDLE_TIMER = 3;
    const UINT IDLE_CLOSE_MS = 5000;
    const UINT_PTR WARM_TIMER = 4;
    const UINT WARM_MS = 15000;
    const UINT FETCH_TIMEOUT = 15000;
    std::deque<fetch_t> g_fetches;
    ICoreWebView2Controller* g_hidden_ctl = nullptr;
    ICoreWebView2* g_hidden = nullptr;
    bool g_hidden_starting = false;
    bool g_fetching = false;
    bool g_away = false;
    std::wstring g_room;

    struct site_t {
        const char* name;
        const wchar_t* url;
        const wchar_t* anon_url;
        const wchar_t* login_js;
        ICoreWebView2CompositionController* comp;
        ICoreWebView2Controller* ctl;
        ICoreWebView2* view;
        HCURSOR cursor;
        bool starting;
        bool anon;
        int login;
        bool warm;
    };

    enum { LOGIN_NONE, LOGIN_PLAIN, LOGIN_STEAM, LOGIN_STEAM_FORM };

    const wchar_t* FACEIT_STEAM_JS = L"(() => { let n = 0; const t = setInterval(() => {"
                                     L" const b = [...document.querySelectorAll('button')].find(b => b.textContent.trim().toLowerCase() === 'login with steam' && b.offsetParent);"
                                     L" if (b || ++n > 30) { clearInterval(t); if (b) b.click(); } }, 500); })()";

    const wchar_t* FACEIT_LOGIN_JS = L"(() => { let n = 0; const t = setInterval(() => {"
                                     L" const b = [...document.querySelectorAll('button')].find(b => b.textContent.trim().toLowerCase() === 'log in' && b.offsetParent);"
                                     L" if (b || ++n > 30) { clearInterval(t); if (b) b.click(); } }, 500); })()";

    const wchar_t* SITE_BLOCK[] = {
        L"*://*.google-analytics.com/*",
        L"*://*.googletagmanager.com/*",
        L"*://analytics.tiktok.com/*",
        L"*://connect.facebook.net/*",
        L"*://www.facebook.com/tr*",
        L"*://www.redditstatic.com/ads/*",
        L"*://pixel-config.reddit.com/*",
        L"*://alb.reddit.com/*",
        L"*://static.ads-twitter.com/*",
        L"*://analytics.twitter.com/*",
        L"*://t.co/i/*",
        L"*://*.ingest.sentry.io/*",
        L"*://static.cloudflareinsights.com/*",
        L"*://analytics.faceitanalytics.com/*",
        L"*://*.doubleclick.net/*",
        L"*://pagead2.googlesyndication.com/*",
        L"*://imasdk.googleapis.com/*",
        L"*://sb.scorecardresearch.com/*",
        L"*://sdk.slice.gg/*",
        L"*://aswpsdkeu.com/*",
        L"*://www.faceit.com/airship/*",
        L"*://*.usercentrics.eu/*",
        L"*://*.zohopublic.eu/*",
        L"*://salesiq.zoho.eu/*",
        L"*://static.zohocdn.com/*",
        L"*://*.mixpanel.com/*",
        L"*://cdn.mxpnl.com/*",
    };

    site_t g_sites[] = {
        {"faceit", L"https://www.faceit.com/en/matchmaking", L"https://www.faceit.com/en", FACEIT_LOGIN_JS},
        {"steam", L"https://steamcommunity.com/my/", L"https://steamcommunity.com/", nullptr},
    };
    site_t* g_site = nullptr;
    std::string g_site_lang = "en";
    RECT g_site_rect = {};
    bool g_site_grab = false;
    bool g_site_hover = false;
    bool g_site_focus = false;

    void capture() {
        IStream* out = nullptr;
        if (FAILED(SHCreateStreamOnFileEx(g_shot.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &out))) {
            dbg::print("[-] cant write screenshot");
            PostQuitMessage(2);
            return;
        }
        g_view->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, out,
                               Callback<ICoreWebView2CapturePreviewCompletedHandler>([out](HRESULT hr) -> HRESULT {
                                   out->Release();
                                   dbg::print("[web] screenshot 0x%08lx", hr);
                                   PostQuitMessage(SUCCEEDED(hr) ? 0 : 2);
                                   return S_OK;
                               }).Get());
    }

    void CALLBACK on_timer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        capture();
    }

    bool resource(int id, const BYTE*& data, DWORD& size) {
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
        HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
        data = h ? (const BYTE*)LockResource(h) : nullptr;
        size = r ? SizeofResource(nullptr, r) : 0;
        return data != nullptr;
    }

    void load_files() {
        const BYTE* data = nullptr;
        DWORD size = 0;
        if (!resource(999, data, size)) {
            dbg::print("[-] no ui inside the exe");
            return;
        }
        std::string index((const char*)data, size);
        size_t at = 0;
        while (at < index.size()) {
            size_t end = index.find('\n', at);
            if (end == std::string::npos)
                end = index.size();
            std::string line = index.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            size_t space = line.find(' ');
            if (space != std::string::npos)
                g_files[text::wide(line.substr(space + 1))] = atoi(line.c_str());
        }
        dbg::print("[web] %zu ui files inside the exe", g_files.size());
    }

    const wchar_t* mime(const std::wstring& path) {
        static const std::pair<const wchar_t*, const wchar_t*> types[] = {
            {L".html", L"text/html"}, {L".js", L"text/javascript"}, {L".css", L"text/css"}, {L".woff2", L"font/woff2"},
            {L".woff", L"font/woff"}, {L".svg", L"image/svg+xml"}, {L".png", L"image/png"}, {L".jpg", L"image/jpeg"}, {L".json", L"application/json"},
        };
        for (auto& [ext, type] : types) {
            size_t n = wcslen(ext);
            if (path.size() >= n && path.compare(path.size() - n, n, ext) == 0)
                return type;
        }
        return L"application/octet-stream";
    }

    bool data_file(ICoreWebView2WebResourceRequestedEventArgs* args, const std::wstring& uri, const wchar_t* host, const wchar_t* dir) {
        std::wstring prefix = std::wstring(L"https://") + host + L"/";
        if (uri.compare(0, prefix.size(), prefix) != 0)
            return false;
        std::wstring path = uri.substr(prefix.size());
        path = path.substr(0, path.find_first_of(L"?#"));
        IStream* body = nullptr;
        if (!path.empty() && path.find(L"..") == std::wstring::npos &&
            path.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./") == std::wstring::npos) {
            std::replace(path.begin(), path.end(), L'/', L'\\');
            SHCreateStreamOnFileEx((g_data_dir + L"\\" + dir + L"\\" + path).c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &body);
        }
        ICoreWebView2WebResourceResponse* resp = nullptr;
        if (body) {
            std::wstring headers = std::wstring(L"Content-Type: ") + mime(path) + L"\r\nCache-Control: max-age=86400\r\nAccess-Control-Allow-Origin: *";
            g_env->CreateWebResourceResponse(body, 200, L"OK", headers.c_str(), &resp);
            body->Release();
        } else {
            g_env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &resp);
        }
        if (resp) {
            args->put_Response(resp);
            resp->Release();
        }
        return true;
    }

    std::string url_decode(const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
                out += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
                i += 2;
            } else {
                out += s[i];
            }
        }
        return out;
    }

    // the saved FACEIT page copy is off together with the early requests in ui/faceit/net.ts
    bool g_page_cache_off = true;

    std::wstring page_cache_file(const std::wstring& path) {
        bool slash = path.size() == 16 && path[15] == L'/';
        if ((path.size() != 15 && !slash) || path[0] != L'/' || !iswlower(path[1]) || !iswlower(path[2]) || path.compare(3, 12, L"/matchmaking") != 0)
            return L"";
        return g_data_dir + L"\\site\\faceit-" + path.substr(1, 2) + L"-matchmaking.html";
    }

    bool serve_page(ICoreWebView2WebResourceRequestedEventArgs* args, const std::wstring& uri) {
        const std::wstring origin = L"https://www.faceit.com";
        if (g_page_cache_off || uri.compare(0, origin.size(), origin) != 0 || uri.find_first_of(L"?#") != std::wstring::npos)
            return false;
        std::wstring file = page_cache_file(uri.substr(origin.size()));
        if (file.empty())
            return false;
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        FILETIME ft = {};
        GetFileTime(h, nullptr, nullptr, &ft);
        LARGE_INTEGER size = {};
        GetFileSizeEx(h, &size);
        std::string html;
        if (size.QuadPart > 0 && size.QuadPart < (1 << 20)) {
            html.resize((size_t)size.QuadPart);
            DWORD got = 0;
            if (!ReadFile(h, html.data(), (DWORD)html.size(), &got, nullptr) || got != html.size())
                html.clear();
        }
        CloseHandle(h);
        size_t head = html.find("<head>");
        if (head == std::string::npos)
            return false;
        ULARGE_INTEGER t;
        t.LowPart = ft.dwLowDateTime;
        t.HighPart = ft.dwHighDateTime;
        long long unix = (long long)(t.QuadPart / 10000000ULL) - 11644473600LL;
        html.insert(head + 6, "<meta name=\"cs2v-cached\" content=\"" + std::to_string(unix) + "\">");
        IStream* body = SHCreateMemStream((const BYTE*)html.data(), (UINT)html.size());
        if (!body)
            return false;
        ICoreWebView2WebResourceResponse* resp = nullptr;
        g_env->CreateWebResourceResponse(body, 200, L"OK", L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store", &resp);
        body->Release();
        if (!resp)
            return false;
        args->put_Response(resp);
        resp->Release();
        return true;
    }

    void keep_page(const std::wstring& path, const std::string& html) {
        std::wstring file = page_cache_file(path);
        if (file.empty() || html.size() > (1 << 20) || html.compare(0, 15, "<!DOCTYPE html>") != 0 || html.find("/_next/static/") == std::string::npos)
            return;
        CreateDirectoryW((g_data_dir + L"\\site").c_str(), nullptr);
        std::wstring tmp = file + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return;
        DWORD put = 0;
        bool ok = WriteFile(h, html.data(), (DWORD)html.size(), &put, nullptr) && put == html.size();
        CloseHandle(h);
        if (ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
            dbg::print("[faceit] page copy saved, %zu bytes", html.size());
        else
            DeleteFileW(tmp.c_str());
    }

    bool clip_file(ICoreWebView2WebResourceRequestedEventArgs* args, ICoreWebView2WebResourceRequest* req, const std::wstring& uri) {
        std::wstring prefix = std::wstring(L"https://") + CLIPS_HOST + L"/";
        if (uri.compare(0, prefix.size(), prefix) != 0)
            return false;
        std::string enc = text::utf8(uri.substr(prefix.size()));
        std::wstring name = text::wide(url_decode(enc.substr(0, enc.find_first_of("?#"))));
        std::wstring dir = clips::dir();
        const wchar_t* ext = L".mp4";
        if (name.compare(0, 6, L"thumb/") == 0) {
            name = name.substr(6);
            dir = clips::meta_dir();
            ext = L".jpg";
        }
        bool ok = !dir.empty() && name.size() > 4 && name.compare(name.size() - 4, 4, ext) == 0 && name.find_first_of(L"\\/:") == std::wstring::npos &&
                  name.find(L"..") == std::wstring::npos;
        HANDLE f = ok ? CreateFileW((dir + L"\\" + name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr)
                      : INVALID_HANDLE_VALUE;
        LARGE_INTEGER size = {};
        ICoreWebView2WebResourceResponse* resp = nullptr;
        if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size) && size.QuadPart > 0) {
            long long total = size.QuadPart, from = 0, to = total - 1;
            bool partial = false;
            ICoreWebView2HttpRequestHeaders* headers = nullptr;
            LPWSTR range = nullptr;
            if (SUCCEEDED(req->get_Headers(&headers)) && SUCCEEDED(headers->GetHeader(L"Range", &range)) && range) {
                long long a = -1, b = -1;
                if (swscanf(range, L"bytes=%lld-%lld", &a, &b) >= 1 && a >= 0 && a < total) {
                    from = a;
                    to = b >= a && b < total ? b : total - 1;
                    partial = true;
                }
                CoTaskMemFree(range);
            }
            if (headers)
                headers->Release();
            to = std::min(to, from + CLIP_SLICE - 1);
            std::vector<uint8_t> buf((size_t)(to - from + 1));
            LARGE_INTEGER pos;
            pos.QuadPart = from;
            DWORD got = 0;
            if (SetFilePointerEx(f, pos, nullptr, FILE_BEGIN) && ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got) {
                IStream* body = SHCreateMemStream(buf.data(), got);
                wchar_t head[256];
                if (wcscmp(ext, L".jpg") == 0)
                    swprintf(head, 256, L"Content-Type: image/jpeg\r\nCache-Control: max-age=31536000");
                else
                    swprintf(head, 256, L"Content-Type: video/mp4\r\nAccept-Ranges: bytes\r\nContent-Range: bytes %lld-%lld/%lld\r\nContent-Length: %lu", from,
                             from + got - 1, total, got);
                g_env->CreateWebResourceResponse(body, partial || got < total ? 206 : 200, partial || got < total ? L"Partial Content" : L"OK", head, &resp);
                if (body)
                    body->Release();
            }
        }
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
        if (!resp)
            g_env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &resp);
        if (resp) {
            args->put_Response(resp);
            resp->Release();
        }
        return true;
    }

    void on_request(ICoreWebView2WebResourceRequestedEventArgs* args) {
        ICoreWebView2WebResourceRequest* req = nullptr;
        LPWSTR uri = nullptr;
        if (FAILED(args->get_Request(&req)) || FAILED(req->get_Uri(&uri))) {
            if (req)
                req->Release();
            return;
        }
        std::wstring path = uri;
        static int seen = 0;
        if (seen++ < 6)
            dbg::print("[t] request %s", text::utf8(path).c_str());
        CoTaskMemFree(uri);
        bool clip = clip_file(args, req, path);
        req->Release();
        if (clip || data_file(args, path, MAPS_HOST, L"maps") || data_file(args, path, AVATARS_HOST, L"avatars"))
            return;
        size_t host = path.find(HOST);
        path = host == std::wstring::npos ? L"/" : path.substr(host + wcslen(HOST));
        path = path.substr(0, path.find_first_of(L"?#"));
        if (path.empty() || path == L"/")
            path = L"/index.html";
        auto it = g_files.find(path);
        const BYTE* data = nullptr;
        DWORD size = 0;
        ICoreWebView2WebResourceResponse* resp = nullptr;
        if (it != g_files.end() && resource(it->second, data, size)) {
            IStream* body = SHCreateMemStream(data, size);
            std::wstring headers = std::wstring(L"Content-Type: ") + mime(path);
            g_env->CreateWebResourceResponse(body, 200, L"OK", headers.c_str(), &resp);
            if (body)
                body->Release();
        } else {
            dbg::print("[web] no ui file %s", text::utf8(path).c_str());
            g_env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &resp);
        }
        if (resp) {
            args->put_Response(resp);
            resp->Release();
        }
    }

    void on_message(ICoreWebView2WebMessageReceivedEventArgs* args) {
        LPWSTR json = nullptr;
        if (FAILED(args->get_WebMessageAsJson(&json)) || !json)
            return;
        std::string msg = text::utf8(json);
        CoTaskMemFree(json);
        bridge::handle(msg);
    }

    void setup_view() {
        ICoreWebView2Settings* s = nullptr;
        if (SUCCEEDED(g_view->get_Settings(&s))) {
            s->put_IsStatusBarEnabled(FALSE);
            s->put_IsZoomControlEnabled(FALSE);
            s->put_AreDefaultContextMenusEnabled(g_dev_url.empty() ? FALSE : TRUE);
            s->put_AreDevToolsEnabled(g_dev_url.empty() ? FALSE : TRUE);
            ICoreWebView2Settings9* s9 = nullptr;
            if (SUCCEEDED(s->QueryInterface(IID_PPV_ARGS(&s9)))) {
                s9->put_IsNonClientRegionSupportEnabled(TRUE);
                s9->Release();
            }
            ICoreWebView2Settings8* s8 = nullptr;
            if (SUCCEEDED(s->QueryInterface(IID_PPV_ARGS(&s8)))) {
                s8->put_IsReputationCheckingRequired(FALSE);
                s8->Release();
            }
            s->Release();
        }
        EventRegistrationToken token;
        g_view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                           [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                               on_message(args);
                                               return S_OK;
                                           })
                                           .Get(),
                                       &token);
        if (g_dev_url.empty()) {
            load_files();
            g_view->AddWebResourceRequestedFilter((std::wstring(L"https://") + HOST + L"/*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        }
        g_view->AddWebResourceRequestedFilter((std::wstring(L"https://") + MAPS_HOST + L"/*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        g_view->AddWebResourceRequestedFilter((std::wstring(L"https://") + AVATARS_HOST + L"/*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        g_view->AddWebResourceRequestedFilter((std::wstring(L"https://") + CLIPS_HOST + L"/*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        g_view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                                             [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                                                 on_request(args);
                                                 return S_OK;
                                             })
                                             .Get(),
                                         &token);
        g_view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                            [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                                                dbg::print("[web] page loaded");
                                                return S_OK;
                                            })
                                            .Get(),
                                        &token);
        std::wstring url = g_dev_url.empty() ? std::wstring(L"https://") + HOST + L"/index.html" : g_dev_url;
        if (!g_page.empty())
            url += L"#" + g_page;
        dbg::print("[t] navigate");
        g_view->Navigate(url.c_str());
    }

    HRESULT on_controller(HRESULT hr, ICoreWebView2Controller* ctl) {
        if (FAILED(hr) || !ctl) {
            dbg::print("[-] webview2 controller failed 0x%08lx", hr);
            return S_OK;
        }
        g_ctl = ctl;
        g_ctl->AddRef();
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(g_ctl->QueryInterface(IID_PPV_ARGS(&c2)))) {
            COREWEBVIEW2_COLOR bg = {g_comp ? (BYTE)0 : (BYTE)255, 14, 15, 18};
            c2->put_DefaultBackgroundColor(bg);
            c2->Release();
        }
        g_ctl->get_CoreWebView2(&g_view);
        resize();
        setup_view();
        if (!IsWindowVisible(g_hwnd) || IsIconic(g_hwnd)) {
            g_away = false;
            away(true);
        }
        if (!g_shot.empty())
            SetTimer(g_hwnd, SHOT_TIMER, g_shot_delay, on_timer);
        dbg::print("[web] ready");
        return S_OK;
    }

    HRESULT windowed() {
        dbg::print("[web] windowed hosting");
        return g_env->CreateCoreWebView2Controller(
            g_hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(on_controller).Get());
    }

    void update_cursor() {
        HCURSOR c = nullptr;
        if (g_comp && SUCCEEDED(g_comp->get_Cursor(&c)) && c)
            g_cursor = c;
    }

    HRESULT on_composition(HRESULT hr, ICoreWebView2CompositionController* cc) {
        if (FAILED(hr) || !cc || FAILED(cc->put_RootVisualTarget(compose::web_visual()))) {
            dbg::print("[-] composition controller failed 0x%08lx", hr);
            return windowed();
        }
        g_comp = cc;
        g_comp->AddRef();
        g_comp->QueryInterface(IID_PPV_ARGS(&g_comp4));
        compose::commit();
        EventRegistrationToken token;
        g_comp->add_CursorChanged(Callback<ICoreWebView2CursorChangedEventHandler>([](ICoreWebView2CompositionController*, IUnknown*) -> HRESULT {
                                      update_cursor();
                                      SetCursor(g_cursor);
                                      return S_OK;
                                  }).Get(),
                                  &token);
        ICoreWebView2Controller* ctl = nullptr;
        g_comp->QueryInterface(IID_PPV_ARGS(&ctl));
        dbg::print("[web] composition hosting");
        on_controller(S_OK, ctl);
        if (ctl)
            ctl->Release();
        return S_OK;
    }

    HRESULT host();

    HRESULT on_environment(HRESULT hr, ICoreWebView2Environment* env) {
        if (FAILED(hr) || !env) {
            dbg::print("[-] webview2 environment failed 0x%08lx", hr);
            MessageBoxW(g_hwnd, L"cs2voice needs the Microsoft Edge WebView2 Runtime. Get it from https://go.microsoft.com/fwlink/p/?LinkId=2124703",
                        L"cs2voice", MB_ICONERROR);
            PostQuitMessage(1);
            return S_OK;
        }
        g_env = env;
        g_env->AddRef();
        dbg::print("[web] environment");
        return g_hwnd ? host() : S_OK;
    }

    HRESULT host() {
        HRESULT hr = E_FAIL;
        ICoreWebView2Environment3* env3 = nullptr;
        if (compose::web_visual() && SUCCEEDED(g_env->QueryInterface(IID_PPV_ARGS(&env3)))) {
            hr = env3->CreateCoreWebView2CompositionController(
                g_hwnd, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(on_composition).Get());
            env3->Release();
            if (SUCCEEDED(hr))
                return S_OK;
        }
        return windowed();
    }

    void fetch_next();

    void hidden_close() {
        if (g_hidden)
            g_hidden->Release();
        if (g_hidden_ctl) {
            g_hidden_ctl->Close();
            g_hidden_ctl->Release();
        }
        g_hidden = nullptr;
        g_hidden_ctl = nullptr;
    }

    void fetch_done(bool ok, const std::string& body) {
        KillTimer(g_hwnd, FETCH_TIMER);
        g_fetching = false;
        if (g_fetches.empty())
            return;
        fetch_t f = std::move(g_fetches.front());
        g_fetches.pop_front();
        f.done(ok, body);
        if (!g_fetching)
            fetch_next();
    }

    void CALLBACK on_fetch_timer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        dbg::print("[web] page fetch timed out");
        fetch_done(false, "");
    }

    void CALLBACK on_idle_timer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        if (g_fetches.empty() && !g_fetching && !g_hidden_starting)
            hidden_close();
    }

    void fetch_next() {
        if (g_fetches.empty()) {
            SetTimer(g_hwnd, IDLE_TIMER, IDLE_CLOSE_MS, on_idle_timer);
            return;
        }
        if (!g_hidden)
            return;
        KillTimer(g_hwnd, IDLE_TIMER);
        g_fetching = true;
        SetTimer(g_hwnd, FETCH_TIMER, FETCH_TIMEOUT, on_fetch_timer);
        g_hidden->Navigate(g_fetches.front().url.c_str());
    }

    void eval_loaded(const std::string& js) {
        std::string params = "{\"expression\":\"" + json::escape(js) + "\",\"awaitPromise\":true,\"returnByValue\":true}";
        g_hidden->CallDevToolsProtocolMethod(L"Runtime.evaluate", text::wide(params).c_str(),
                                             Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([](HRESULT hr, LPCWSTR result) -> HRESULT {
                                                 json_t v;
                                                 std::string err;
                                                 if (FAILED(hr) || !result || !json::parse(text::utf8(result), v, err))
                                                     return S_OK;
                                                 const json_t* r = json::at(v, "result");
                                                 std::string body = r ? json::str(json::at(*r, "value")) : "";
                                                 if (g_fetching && !body.empty() && body != "null")
                                                     fetch_done(true, body);
                                                 return S_OK;
                                             }).Get());
    }

    void on_fetch_loaded() {
        if (!g_fetching)
            return;
        if (!g_fetches.empty() && !g_fetches.front().js.empty()) {
            eval_loaded(g_fetches.front().js);
            return;
        }
        g_hidden->ExecuteScript(L"document.body ? document.body.innerText : ''",
                                Callback<ICoreWebView2ExecuteScriptCompletedHandler>([](HRESULT hr, LPCWSTR result) -> HRESULT {
                                    json_t v;
                                    std::string err;
                                    if (FAILED(hr) || !result || !json::parse(text::utf8(result), v, err))
                                        return S_OK;
                                    std::string body = json::str(&v);
                                    if (g_fetching && !body.empty() && (body[0] == '{' || body[0] == '['))
                                        fetch_done(true, body);
                                    return S_OK;
                                }).Get());
    }

    HRESULT on_hidden_controller(HRESULT hr, ICoreWebView2Controller* ctl) {
        g_hidden_starting = false;
        if (FAILED(hr) || !ctl) {
            dbg::print("[-] hidden webview failed 0x%08lx", hr);
            while (!g_fetches.empty())
                fetch_done(false, "");
            return S_OK;
        }
        g_hidden_ctl = ctl;
        g_hidden_ctl->AddRef();
        g_hidden_ctl->put_IsVisible(FALSE);
        g_hidden_ctl->get_CoreWebView2(&g_hidden);
        EventRegistrationToken token;
        g_hidden->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                              [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                                                  on_fetch_loaded();
                                                  return S_OK;
                                              })
                                              .Get(),
                                          &token);
        fetch_next();
        return S_OK;
    }

    void eval_page(const std::wstring& url, const std::string& js, page_fn_t done) {
        fetch_page(url, std::move(done), js);
    }

    void fetch_page(const std::wstring& url, page_fn_t done, const std::string& js) {
        g_fetches.push_back({url, std::move(done), js});
        if (g_fetching || g_hidden_starting)
            return;
        if (g_hidden) {
            fetch_next();
            return;
        }
        if (!g_env) {
            fetch_done(false, "");
            return;
        }
        g_hidden_starting = true;
        g_env->CreateCoreWebView2Controller(g_hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(on_hidden_controller).Get());
    }

    int site_index(const site_t* st) {
        return (int)(st - g_sites);
    }

    void site_place(site_t& st) {
        if (!st.ctl)
            return;
        bool on = &st == g_site;
        if (!on && IsRectEmpty(&g_site_rect)) {
            RECT r;
            GetClientRect(g_hwnd, &r);
            st.ctl->put_Bounds(r);
        }
        if (on) {
            IDCompositionVisual* v = compose::site_visual(site_index(&st));
            if (v) {
                v->SetOffsetX((float)g_site_rect.left);
                v->SetOffsetY((float)g_site_rect.top);
            }
            RECT r = {0, 0, g_site_rect.right - g_site_rect.left, g_site_rect.bottom - g_site_rect.top};
            st.ctl->put_Bounds(r);
        }
        if (!on && st.warm) {
            IDCompositionVisual* v = compose::site_visual(site_index(&st));
            if (v) {
                v->SetOffsetX(-30000.0f);
                v->SetOffsetY(-30000.0f);
            }
        }
        st.ctl->put_IsVisible((on || st.warm) && !g_away ? TRUE : FALSE);
        compose::commit();
    }

    bool plain(const std::string& s, const char* allowed, size_t max) {
        return !s.empty() && s.size() <= max && s.find_first_not_of(allowed) == std::string::npos;
    }

    const char* HOST_CHARS = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-";
    const char* ID_CHARS = "abcdefghijklmnopqrstuvwxyz0123456789-";

    bool server_ok(const std::string& ip, const std::string& port) {
        int n = atoi(port.c_str());
        return plain(ip, HOST_CHARS, 253) && plain(port, "0123456789", 5) && n > 0 && n < 65536;
    }

    void on_faceit_match(const std::string& body) {
        json_t j;
        std::string err;
        if (!json::parse(body, j, err))
            return;
        std::string id = json::str(json::at(j, "id"));
        if (id.empty()) {
            post("{\"type\":\"faceit_match\",\"id\":\"\"}");
            return;
        }
        std::string state = json::str(json::at(j, "state"));
        std::string map = json::str(json::at(j, "map"));
        std::string ip = json::str(json::at(j, "ip"));
        std::string port = std::to_string((int)json::num(json::at(j, "port")));
        if (!plain(id, ID_CHARS, 64) || !plain(state, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_", 32))
            return;
        if (!map.empty() && !plain(map, "abcdefghijklmnopqrstuvwxyz0123456789_", 48))
            map.clear();
        if (!server_ok(ip, port)) {
            ip.clear();
            port = "0";
        }
        post("{\"type\":\"faceit_match\",\"id\":\"" + id + "\",\"state\":\"" + state + "\",\"map\":\"" + map + "\",\"ip\":\"" + ip + "\",\"port\":" + port + "}");
    }

    // Asks FACEIT for the player's live match in the hidden view, for when the FACEIT tab was never opened.
    const char* FACEIT_LIVE_JS = R"JS((async () => {
  if (location.host !== 'www.faceit.com' || document.title === 'Just a moment...') return null
  const get = async u => { const r = await fetch(u, { credentials: 'include' }); return r.ok ? r.json() : null }
  const me = await get('/api/users/v1/sessions/me').catch(() => null)
  const u = me && (me.payload || me)
  const uid = u && (u.id || u.guid || u.user_id)
  if (!uid) return JSON.stringify({ id: '' })
  const g = await get('/api/match/v1/matches/groupByState?userId=' + uid).catch(() => null)
  const groups = (g && (g.payload || g)) || {}
  for (const [state, list] of Object.entries(groups)) {
    if (/^(FINISHED|CANCELLED|ABORTED)$/.test(state) || !Array.isArray(list)) continue
    for (const m of list) {
      const id = m && (m.id || m.matchId)
      if (typeof id !== 'string' || !id) continue
      const full = await get('/api/match/v2/match/' + id).catch(() => null)
      const p = (full && (full.payload || full)) || {}
      const pick = p.voting && p.voting.map && p.voting.map.pick
      const srv = (p.clientCustom && p.clientCustom.server) || {}
      return JSON.stringify({ id, state: String(p.state || p.status || state), map: String((Array.isArray(pick) && pick[0]) || ''), ip: typeof srv.ip === 'string' ? srv.ip : '', port: Number(srv.port) || 0 })
    }
  }
  return JSON.stringify({ id: '' })
})())JS";

    void faceit_live() {
        eval_page(L"https://www.faceit.com/api/time", FACEIT_LIVE_JS, [](bool ok, const std::string& body) {
            if (!ok || body.empty() || body == "null")
                return;
            dbg::print("[faceit] live match check: %s", body.find("\"id\":\"\"") != std::string::npos ? "none" : "found");
            on_faceit_match(body);
        });
    }

    void on_faceit_found(bool on) {
        static bool was = false;
        if (on == was)
            return;
        was = on;
        dbg::print("[faceit] match found window %s", on ? "open" : "closed");
        post(std::string("{\"type\":\"faceit_found\",\"on\":") + (on ? "true" : "false") + "}");
    }

    bool on_faceit_page(const std::wstring& w) {
        if (w.rfind(L"cs2v-found:", 0) == 0) {
            on_faceit_found(w.substr(11) == L"1");
            return true;
        }
        if (w.rfind(L"cs2v-match:", 0) == 0) {
            if (w.size() < 600)
                on_faceit_match(text::utf8(w.substr(11)));
            return true;
        }
        if (w.rfind(L"cs2v-copy:", 0) == 0) {
            std::string addr = text::utf8(w.substr(10));
            size_t colon = addr.rfind(':');
            if (colon != std::string::npos && server_ok(addr.substr(0, colon), addr.substr(colon + 1))) {
                std::string cmd = "connect " + addr;
                files::clip(g_hwnd, cmd);
                post("{\"type\":\"copied\",\"text\":\"" + json::escape(cmd) + "\"}");
                dbg::print("[faceit] server address copied");
            }
            return true;
        }
        if (w.rfind(L"cs2v-open:", 0) == 0) {
            std::string id = text::utf8(w.substr(10));
            if (plain(id, ID_CHARS, 64))
                post("{\"type\":\"faceit_open\",\"match\":\"" + id + "\"}");
            return true;
        }
        return false;
    }

    bool launch_scheme(const wchar_t* uri) {
        return uri && (wcsncmp(uri, L"steam://", 8) == 0 || wcsncmp(uri, L"faceitac://", 11) == 0);
    }

    HRESULT on_popup(ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
        LPWSTR uri = nullptr;
        args->get_Uri(&uri);
        if (launch_scheme(uri) && wcslen(uri) < 512) {
            args->put_Handled(TRUE);
            ShellExecuteW(g_hwnd, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
            dbg::print("[site] opened %ls instead of a new window", wcsncmp(uri, L"steam://", 8) == 0 ? L"a steam link" : L"the faceit client");
        } else if (uri) {
            std::wstring w = uri;
            size_t host = w.find(L"://");
            size_t cut = w.find(L'/', host == std::wstring::npos ? 0 : host + 3);
            dbg::print("[site] new window %ls", w.substr(0, std::min(cut, (size_t)80)).c_str());
        }

        CoTaskMemFree(uri);
        return S_OK;
    }

    void watch_schemes(site_t& st) {
        EventRegistrationToken popup;
        st.view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(on_popup).Get(), &popup);

        ICoreWebView2_18* v18 = nullptr;
        if (FAILED(st.view->QueryInterface(IID_PPV_ARGS(&v18))) || !v18)
            return;
        EventRegistrationToken token;
        v18->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>(
                                                [](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) -> HRESULT {
                                                    LPWSTR uri = nullptr, origin = nullptr;
                                                    args->get_Uri(&uri);
                                                    args->get_InitiatingOrigin(&origin);
                                                    bool ours = origin && (wcscmp(origin, L"https://www.faceit.com") == 0 || wcscmp(origin, L"https://steamcommunity.com") == 0);
                                                    if (ours && launch_scheme(uri) && wcslen(uri) < 512) {
                                                        args->put_Cancel(TRUE);
                                                        ShellExecuteW(g_hwnd, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
                                                        dbg::print("[site] opened %ls", wcsncmp(uri, L"steam://", 8) == 0 ? L"a steam link" : L"the faceit client");
                                                    }
                                                    CoTaskMemFree(uri);
                                                    CoTaskMemFree(origin);
                                                    return S_OK;
                                                })
                                                .Get(),
                                            &token);
        v18->Release();
    }

    HRESULT on_site(site_t& st, HRESULT hr, ICoreWebView2CompositionController* cc) {
        st.starting = false;
        if (FAILED(hr) || !cc || FAILED(cc->put_RootVisualTarget(compose::site_visual(site_index(&st))))) {
            dbg::print("[-] %s view failed 0x%08lx", st.name, hr);
            return S_OK;
        }
        st.comp = cc;
        st.comp->AddRef();
        st.comp->QueryInterface(IID_PPV_ARGS(&st.ctl));
        st.ctl->get_CoreWebView2(&st.view);
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(st.ctl->QueryInterface(IID_PPV_ARGS(&c2)))) {
            c2->put_DefaultBackgroundColor({255, 14, 15, 18});
            c2->Release();
        }
        ICoreWebView2Settings* s = nullptr;
        if (SUCCEEDED(st.view->get_Settings(&s))) {
            s->put_IsStatusBarEnabled(FALSE);
            s->Release();
        }
        site_t* p = &st;
        EventRegistrationToken token;
        watch_schemes(st);
        {
            ICoreWebView2_22* v22 = nullptr;
            st.view->QueryInterface(IID_PPV_ARGS(&v22));
            for (const wchar_t* f : SITE_BLOCK) {
                if (v22)
                    v22->AddWebResourceRequestedFilterWithRequestSourceKinds(f, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL, COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL);
                else
                    st.view->AddWebResourceRequestedFilter(f, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
            }
            if (v22)
                v22->Release();
            if (std::string(st.name) == "faceit")
                st.view->AddWebResourceRequestedFilter(L"https://www.faceit.com/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT);
            st.view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                                                  [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                                                      COREWEBVIEW2_WEB_RESOURCE_CONTEXT ctx = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
                                                      args->get_ResourceContext(&ctx);
                                                      if (ctx == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
                                                          ICoreWebView2WebResourceRequest* req = nullptr;
                                                          LPWSTR uri = nullptr, method = nullptr;
                                                          if (SUCCEEDED(args->get_Request(&req)) && req) {
                                                              req->get_Uri(&uri);
                                                              req->get_Method(&method);
                                                              req->Release();
                                                          }
                                                          std::wstring u = uri ? uri : L"";
                                                          bool get = method && wcscmp(method, L"GET") == 0;
                                                          CoTaskMemFree(uri);
                                                          CoTaskMemFree(method);
                                                          if (get && wcsncmp(u.c_str(), L"https://www.faceit.com/", 23) == 0) {
                                                              serve_page(args, u);
                                                              return S_OK;
                                                          }
                                                      }
                                                      ICoreWebView2WebResourceResponse* resp = nullptr;
                                                      if (SUCCEEDED(g_env->CreateWebResourceResponse(nullptr, 403, L"Blocked", L"", &resp)) && resp) {
                                                          args->put_Response(resp);
                                                          resp->Release();
                                                      }
                                                      return S_OK;
                                                  })
                                                  .Get(),
                                              &token);
        }
        st.comp->add_CursorChanged(Callback<ICoreWebView2CursorChangedEventHandler>([p](ICoreWebView2CompositionController* c, IUnknown*) -> HRESULT {
                                       HCURSOR h = nullptr;
                                       if (SUCCEEDED(c->get_Cursor(&h)) && h)
                                           p->cursor = h;
                                       if (g_site == p && g_site_hover)
                                           SetCursor(p->cursor);
                                       return S_OK;
                                   }).Get(),
                                   &token);
        st.view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                             [p](ICoreWebView2* v, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                                                 LPWSTR uri = nullptr;
                                                 v->get_Source(&uri);
                                                 BOOL ok = FALSE;
                                                 args->get_IsSuccess(&ok);
                                                 dbg::print("[%s] %s %s", p->name, ok ? "loaded" : "failed", uri ? text::utf8(uri).c_str() : "");
                                                 bool home = uri && wcsncmp(uri, L"https://www.faceit.com/", 23) == 0;
                                                 bool form = uri && wcsncmp(uri, L"https://accounts.faceit.com/", 28) == 0;
                                                 CoTaskMemFree(uri);
                                                 if (!ok || !p->login_js || p->login == LOGIN_NONE)
                                                     return S_OK;
                                                 if (form) {
                                                     if (p->login != LOGIN_PLAIN)
                                                         v->ExecuteScript(FACEIT_STEAM_JS, nullptr);
                                                     p->login = LOGIN_NONE;
                                                 } else if (home && p->login != LOGIN_STEAM_FORM) {
                                                     p->login = p->login == LOGIN_STEAM ? LOGIN_STEAM_FORM : LOGIN_NONE;
                                                     v->ExecuteScript(p->login_js, nullptr);
                                                 }
                                                 return S_OK;
                                             })
                                             .Get(),
                                         &token);
        st.view->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>([p](ICoreWebView2* v, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
                                       LPWSTR uri = nullptr;
                                       v->get_Source(&uri);
                                       if (uri) {
                                           post("{\"type\":\"site_nav\",\"name\":\"" + std::string(p->name) + "\",\"url\":\"" + json::escape(text::utf8(uri)) + "\"}");
                                           CoTaskMemFree(uri);
                                       }
                                       return S_OK;
                                   }).Get(),
                                   &token);
        if (std::string(st.name) == "faceit") {
            if (g_files.empty())
                load_files();
            auto it = g_files.find(L"/faceit.js");
            const BYTE* data = nullptr;
            DWORD size = 0;
            if (it != g_files.end() && resource(it->second, data, size)) {
                std::wstring js = L"window.__cs2vLang='" + text::wide(g_site_lang) + L"';" + text::wide(std::string((const char*)data, size));
                st.view->AddScriptToExecuteOnDocumentCreated(js.c_str(), nullptr);
            } else {
                dbg::print("[faceit] no faceit.js inside the exe");
            }
            st.view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                                [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                                    LPWSTR src = nullptr, msg = nullptr;
                                                    args->get_Source(&src);
                                                    bool ours = src && wcsncmp(src, L"https://www.faceit.com/", 23) == 0;
                                                    CoTaskMemFree(src);
                                                    if (!ours || FAILED(args->TryGetWebMessageAsString(&msg)) || !msg)
                                                        return S_OK;
                                                    std::wstring w = msg;
                                                    CoTaskMemFree(msg);
                                                    if (on_faceit_page(w))
                                                        return S_OK;
                                                    if (w.rfind(L"cs2v-html:", 0) == 0) {
                                                        size_t br = w.find(L'\n');
                                                        if (br != std::wstring::npos)
                                                            keep_page(w.substr(10, br - 10), text::utf8(w.substr(br + 1)));
                                                        return S_OK;
                                                    }
                                                    if (w.rfind(L"cs2v-html-bad:", 0) == 0) {
                                                        std::wstring file = page_cache_file(w.substr(14));
                                                        g_page_cache_off = true;
                                                        if (!file.empty() && DeleteFileW(file.c_str()))
                                                            dbg::print("[faceit] page copy dropped, a script failed to load");
                                                        return S_OK;
                                                    }
                                                    if (w.size() > 120 || w.rfind(L"cs2v:", 0) != 0)
                                                        return S_OK;
                                                    std::string what;
                                                    for (wchar_t c : w.substr(5))
                                                        what += c >= 32 && c < 127 ? (char)c : '?';
                                                    static std::set<std::string> seen;
                                                    if (seen.insert(what).second)
                                                        dbg::print("[faceit] %s", what.c_str());
                                                    return S_OK;
                                                })
                                                .Get(),
                                            &token);
        }
        site_place(st);
        bool room = &st == &g_sites[0] && !g_room.empty();
        st.view->Navigate(room ? g_room.c_str() : st.anon ? st.anon_url : st.url);
        g_room.clear();
        dbg::print("[%s] ready", st.name);
        return S_OK;
    }

    void site_create(site_t* st);

    void site(const std::string& name, bool on, bool anon, const std::string& login, int x, int y, int w, int h) {
        site_t* st = nullptr;
        for (site_t& s : g_sites)
            if (name == s.name)
                st = &s;
        if (!st || (!on && g_site != st))
            return;
        if (g_site && (g_site != st || !on)) {
            if (g_site_hover && g_site->comp)
                g_site->comp->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE, COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, POINT{});
            g_site_hover = false;
            g_site_grab = false;
            if (g_site_focus)
                focus();
        }
        site_t* old = g_site;
        g_site = on ? st : nullptr;
        if (on)
            st->warm = false;
        if (on)
            g_site_rect = {x, y, x + std::max(w, 1), y + std::max(h, 1)};
        if (old && old != g_site)
            site_place(*old);
        bool ask = on && !anon && !login.empty();
        if (ask)
            st->login = login == "steam" ? LOGIN_STEAM : LOGIN_PLAIN;
        if (on && (anon != st->anon || ask)) {
            st->anon = anon;
            if (st->view && (ask || wcscmp(st->url, st->anon_url) != 0))
                st->view->Navigate(anon ? st->anon_url : st->url);
        }
        if (st->ctl) {
            site_place(*st);
            return;
        }
        if (on)
            site_create(st);
    }

    void CALLBACK on_warm_timer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        for (site_t& s : g_sites)
            if (s.warm) {
                s.warm = false;
                site_place(s);
            }
    }

    void site_warm(const std::string& name, bool anon) {
        for (site_t& s : g_sites) {
            if (name != s.name || s.ctl || s.starting || g_site == &s)
                continue;
            s.anon = anon;
            s.warm = true;
            site_create(&s);
            SetTimer(g_hwnd, WARM_TIMER, WARM_MS, on_warm_timer);
            dbg::print("[%s] warming up", s.name);
        }
    }

    void site_create(site_t* st) {
        ICoreWebView2Environment3* env3 = nullptr;
        if (st->starting || st->ctl || !g_env || !compose::site_visual(site_index(st)) || FAILED(g_env->QueryInterface(IID_PPV_ARGS(&env3))))
            return;
        st->starting = true;
        env3->CreateCoreWebView2CompositionController(
            g_hwnd, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>([st](HRESULT hr, ICoreWebView2CompositionController* cc) -> HRESULT {
                        return on_site(*st, hr, cc);
                    }).Get());
        env3->Release();
    }

    void site_sign_out(const std::string& name) {
        static const std::pair<const char*, std::vector<const wchar_t*>> ORIGINS[] = {
            {"steam", {L"https://steamcommunity.com", L"https://store.steampowered.com", L"https://login.steampowered.com", L"https://help.steampowered.com", L"https://checkout.steampowered.com"}},
            {"faceit", {L"https://www.faceit.com", L"https://faceit.com", L"https://accounts.faceit.com"}},
        };
        const std::vector<const wchar_t*>* origins = nullptr;
        for (const auto& [n, list] : ORIGINS)
            if (name == n)
                origins = &list;
        if (!origins || !g_view)
            return;
        ICoreWebView2_2* v2 = nullptr;
        ICoreWebView2CookieManager* cookies = nullptr;
        if (SUCCEEDED(g_view->QueryInterface(IID_PPV_ARGS(&v2))))
            v2->get_CookieManager(&cookies);
        for (const wchar_t* o : *origins) {
            std::wstring params = std::wstring(L"{\"origin\":\"") + o + L"\",\"storageTypes\":\"all\"}";
            g_view->CallDevToolsProtocolMethod(L"Storage.clearDataForOrigin", params.c_str(), nullptr);
            if (!cookies)
                continue;
            cookies->AddRef();
            cookies->GetCookies(o, Callback<ICoreWebView2GetCookiesCompletedHandler>([cookies](HRESULT hr, ICoreWebView2CookieList* list) -> HRESULT {
                                       UINT count = 0;
                                       if (SUCCEEDED(hr) && list && SUCCEEDED(list->get_Count(&count)))
                                           for (UINT i = 0; i < count; i++) {
                                               ICoreWebView2Cookie* c = nullptr;
                                               if (SUCCEEDED(list->GetValueAtIndex(i, &c)) && c) {
                                                   cookies->DeleteCookie(c);
                                                   c->Release();
                                               }
                                           }
                                       cookies->Release();
                                       return S_OK;
                                   }).Get());
        }
        if (cookies)
            cookies->Release();
        if (v2)
            v2->Release();
        for (site_t& st : g_sites)
            if (name == st.name && st.view)
                st.view->Navigate(st.anon ? st.anon_url : st.url);
        dbg::print("[%s] signed out", name.c_str());
        post("{\"type\":\"site_signed_out\",\"name\":\"" + json::escape(name) + "\"}");
    }

    void site_message(const std::string& name, const std::string& msg) {
        for (site_t& st : g_sites)
            if (name == st.name && st.view)
                st.view->PostWebMessageAsString(text::wide(msg).c_str());
    }

    void faceit_room(const std::string& id) {
        if (!plain(id, ID_CHARS, 64))
            return;

        std::wstring url = L"https://www.faceit.com/en/cs2/room/" + text::wide(id);
        if (g_sites[0].view)
            g_sites[0].view->Navigate(url.c_str());
        else
            g_room = url;

        dbg::print("[faceit] opening the match room");
    }

    void faceit_join(const std::string& ip, const std::string& port) {
        if (!server_ok(ip, port))
            return;
        std::wstring uri = L"steam://connect/" + text::wide(ip + ":" + port);
        ICoreWebView2* v = g_sites[0].view;
        if (!v) {
            ShellExecuteW(g_hwnd, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        v->ExecuteScript(L"window.__cs2vJoin ? window.__cs2vJoin() : false", Callback<ICoreWebView2ExecuteScriptCompletedHandler>([uri](HRESULT hr, LPCWSTR result) -> HRESULT {
                             bool clicked = SUCCEEDED(hr) && result && wcscmp(result, L"true") == 0;
                             dbg::print("[faceit] join %s", clicked ? "through the match room" : "with steam://connect");
                             if (!clicked)
                                 ShellExecuteW(g_hwnd, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                             return S_OK;
                         }).Get());
    }

    void site_lang(const std::string& lang) {
        if (lang.size() >= 2 && lang.size() <= 5 && lang.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") == std::string::npos)
            g_site_lang = lang;
    }

    void site_go(const std::string& name, int delta) {
        for (site_t& st : g_sites) {
            if (name != st.name || !st.view)
                continue;
            BOOL can = FALSE;
            if (delta < 0 && SUCCEEDED(st.view->get_CanGoBack(&can)) && can)
                st.view->GoBack();
            else if (delta > 0 && SUCCEEDED(st.view->get_CanGoForward(&can)) && can)
                st.view->GoForward();
        }
    }

    void site_reload(const std::string& name) {
        for (site_t& st : g_sites)
            if (name == st.name && st.view)
                st.view->Reload();
    }

    void steam_session() {
        ICoreWebView2_2* v2 = nullptr;
        ICoreWebView2CookieManager* cookies = nullptr;
        if (!g_view || FAILED(g_view->QueryInterface(IID_PPV_ARGS(&v2))) || FAILED(v2->get_CookieManager(&cookies))) {
            if (v2)
                v2->Release();
            post("{\"type\":\"steam_session\",\"on\":false}");
            return;
        }
        cookies->GetCookies(L"https://steamcommunity.com", Callback<ICoreWebView2GetCookiesCompletedHandler>([](HRESULT hr, ICoreWebView2CookieList* list) -> HRESULT {
                                                               bool on = false;
                                                               UINT count = 0;
                                                               if (SUCCEEDED(hr) && list && SUCCEEDED(list->get_Count(&count))) {
                                                                   for (UINT i = 0; i < count && !on; i++) {
                                                                       ICoreWebView2Cookie* c = nullptr;
                                                                       LPWSTR name = nullptr;
                                                                       if (SUCCEEDED(list->GetValueAtIndex(i, &c)) && SUCCEEDED(c->get_Name(&name)) && name)
                                                                           on = wcscmp(name, L"steamLoginSecure") == 0;
                                                                       CoTaskMemFree(name);
                                                                       if (c)
                                                                           c->Release();
                                                                   }
                                                               }
                                                               dbg::print("[steam] session %s", on ? "yes" : "no");
                                                               post(std::string("{\"type\":\"steam_session\",\"on\":") + (on ? "true" : "false") + "}");
                                                               return S_OK;
                                                           }).Get());
        cookies->Release();
        v2->Release();
    }

    void site_close() {
        g_site = nullptr;
        for (site_t& st : g_sites) {
            if (st.view)
                st.view->Release();
            if (st.ctl) {
                st.ctl->Close();
                st.ctl->Release();
            }
            if (st.comp)
                st.comp->Release();
            st.view = nullptr;
            st.ctl = nullptr;
            st.comp = nullptr;
        }
    }

    bool installed() {
        LPWSTR ver = nullptr;
        if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &ver)) || !ver)
            return false;
        dbg::print("[web] webview2 %s", text::utf8(ver).c_str());
        CoTaskMemFree(ver);
        return true;
    }

    bool runtime() {
        if (installed())
            return true;
        dbg::print("[-] no webview2 runtime");
        if (MessageBoxW(nullptr, L"cs2voice needs the Microsoft Edge WebView2 Runtime, which is missing on this PC.\n\nDownload and install it from Microsoft now?",
                        L"cs2voice", MB_YESNO | MB_ICONQUESTION) != IDYES)
            return false;
        std::string setup;
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring path = std::wstring(tmp) + L"MicrosoftEdgeWebview2Setup.exe";
        FILE* f = net::get(L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", setup) ? _wfopen(path.c_str(), L"wb") : nullptr;
        bool ok = f && fwrite(setup.data(), 1, setup.size(), f) == setup.size();
        if (f)
            fclose(f);
        SHELLEXECUTEINFOW sei = {sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpFile = path.c_str();
        sei.lpParameters = L"/silent /install";
        sei.nShow = SW_HIDE;
        if (ok && ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, INFINITE);
            CloseHandle(sei.hProcess);
        }
        DeleteFileW(path.c_str());
        if (installed())
            return true;
        MessageBoxW(nullptr, L"The WebView2 Runtime could not be installed. Get it from https://go.microsoft.com/fwlink/p/?LinkId=2124703", L"cs2voice",
                    MB_ICONERROR);
        return false;
    }

    bool start(const std::wstring& profile_dir, const std::wstring& devtools_port) {
        Microsoft::WRL::ComPtr<CoreWebView2EnvironmentOptions> options;
        if (!devtools_port.empty()) {
            options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
            options->put_AdditionalBrowserArguments((L"--remote-debugging-port=" + devtools_port).c_str());
            dbg::print("[web] devtools on port %s", text::utf8(devtools_port).c_str());
        }
        dbg::print("[t] create environment");
        HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, profile_dir.c_str(), options.Get(), Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(on_environment).Get());
        if (FAILED(hr)) {
            dbg::print("[-] webview2 create failed 0x%08lx", hr);
            return false;
        }
        return true;
    }

    bool init(HWND hwnd, const std::wstring& dev_url, const std::wstring& data_dir) {
        g_data_dir = data_dir;
        g_dev_url = dev_url;
        compose::init(hwnd);
        g_hwnd = hwnd;
        if (g_env)
            host();
        return true;
    }

    void cleanup() {
        g_fetches.clear();
        hidden_close();
        site_close();
        if (g_view)
            g_view->Release();
        if (g_ctl) {
            g_ctl->Close();
            g_ctl->Release();
        }
        if (g_comp4)
            g_comp4->Release();
        if (g_comp)
            g_comp->Release();
        if (g_env)
            g_env->Release();
        g_view = nullptr;
        g_ctl = nullptr;
        g_comp4 = nullptr;
        g_comp = nullptr;
        g_env = nullptr;
        compose::cleanup();
    }

    void memory_level(ICoreWebView2* view, bool low) {
        ICoreWebView2_19* v19 = nullptr;
        if (view && SUCCEEDED(view->QueryInterface(IID_PPV_ARGS(&v19)))) {
            v19->put_MemoryUsageTargetLevel(low ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
            v19->Release();
        }
    }

    void away(bool on) {
        if (on == g_away || !g_shot.empty())
            return;
        g_away = on;
        if (g_ctl)
            g_ctl->put_IsVisible(on ? FALSE : TRUE);
        memory_level(g_view, on);
        for (site_t& st : g_sites) {
            memory_level(st.view, on);
            site_place(st);
        }
        dbg::print("[web] window %s", on ? "away, pages hidden and set to low memory" : "back, pages visible");
    }

    void resize() {
        if (!g_ctl)
            return;
        RECT r;
        GetClientRect(g_hwnd, &r);
        g_ctl->put_Bounds(r);
    }

    bool mouse(UINT msg, WPARAM wp, LPARAM lp) {
        if (!g_comp)
            return false;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        UINT32 data = 0;
        UINT keys = GET_KEYSTATE_WPARAM(wp);
        const UINT BUTTONS = MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2;
        switch (msg) {
        case WM_MOUSEMOVE:
            if (!g_tracking) {
                TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, g_hwnd, 0};
                g_tracking = TrackMouseEvent(&t) != FALSE;
            }
            break;
        case WM_MOUSELEAVE:
            g_tracking = false;
            pt = {};
            keys = 0;
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
            SetCapture(g_hwnd);
            break;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP:
            if (!(keys & BUTTONS))
                ReleaseCapture();
            break;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            ScreenToClient(g_hwnd, &pt);
            data = (UINT32)(int32_t)GET_WHEEL_DELTA_WPARAM(wp);
            break;
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDBLCLK:
            break;
        default:
            return false;
        }
        if (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP || msg == WM_XBUTTONDBLCLK)
            data = GET_XBUTTON_WPARAM(wp);
        bool down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_XBUTTONDOWN;
        bool in_site = g_site && g_site->comp && msg != WM_MOUSELEAVE && (g_site_grab || PtInRect(&g_site_rect, pt));
        if (in_site != g_site_hover && msg != WM_MOUSELEAVE) {
            POINT none = {};
            if (in_site)
                g_comp->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE, COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, none);
            else if (g_site && g_site->comp)
                g_site->comp->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE, COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, none);
            g_site_hover = in_site;
        }
        if (msg == WM_MOUSELEAVE && g_site_hover && g_site && g_site->comp) {
            g_site_hover = false;
            g_site->comp->SendMouseInput((COREWEBVIEW2_MOUSE_EVENT_KIND)msg, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)keys, data, pt);
            return true;
        }
        if (in_site) {
            if (down) {
                g_site_grab = true;
                if (!g_site_focus) {
                    g_site_focus = true;
                    g_site->ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
                }
            } else if (!(keys & BUTTONS)) {
                g_site_grab = false;
            }
            POINT local = {pt.x - g_site_rect.left, pt.y - g_site_rect.top};
            g_site->comp->SendMouseInput((COREWEBVIEW2_MOUSE_EVENT_KIND)msg, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)keys, data, local);
            return true;
        }
        if (down && g_site_focus)
            focus();
        g_comp->SendMouseInput((COREWEBVIEW2_MOUSE_EVENT_KIND)msg, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)keys, data, pt);
        return true;
    }

    bool cursor() {
        if (!g_comp)
            return false;
        if (g_site_hover && g_site && g_site->cursor) {
            SetCursor(g_site->cursor);
            return true;
        }
        if (!g_cursor)
            update_cursor();
        SetCursor(g_cursor ? g_cursor : LoadCursorW(nullptr, IDC_ARROW));
        return true;
    }

    int hit(POINT client) {
        if (g_site && g_site->comp && PtInRect(&g_site_rect, client))
            return 0;
        COREWEBVIEW2_NON_CLIENT_REGION_KIND kind = COREWEBVIEW2_NON_CLIENT_REGION_KIND_CLIENT;
        if (!g_comp4 || FAILED(g_comp4->GetNonClientRegionAtPoint(client, &kind)))
            return 0;
        return kind == COREWEBVIEW2_NON_CLIENT_REGION_KIND_CAPTION ? HTCAPTION : 0;
    }

    void focus() {
        g_site_focus = false;
        if (g_ctl)
            g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }

    void screenshot(const std::wstring& path, const std::wstring& page, UINT delay_ms) {
        if (delay_ms)
            g_shot_delay = delay_ms;
        g_shot = path;
        g_page = page;
    }

    void post(const std::string& json) {
        if (!g_view) {
            g_pending.push_back(json);
            return;
        }
        for (const std::string& p : g_pending)
            g_view->PostWebMessageAsString(text::wide(p).c_str());
        g_pending.clear();
        g_view->PostWebMessageAsString(text::wide(json).c_str());
    }

    void post_buffer(const std::string& bytes, const std::string& json) {
        ICoreWebView2Environment12* env = nullptr;
        ICoreWebView2_17* view = nullptr;
        ICoreWebView2SharedBuffer* buf = nullptr;
        BYTE* p = nullptr;
        bool ok = g_env && g_view && SUCCEEDED(g_env->QueryInterface(IID_PPV_ARGS(&env))) &&
                  SUCCEEDED(g_view->QueryInterface(IID_PPV_ARGS(&view))) && SUCCEEDED(env->CreateSharedBuffer(bytes.size(), &buf)) &&
                  SUCCEEDED(buf->get_Buffer(&p));
        if (ok) {
            memcpy(p, bytes.data(), bytes.size());
            ok = SUCCEEDED(view->PostSharedBufferToScript(buf, COREWEBVIEW2_SHARED_BUFFER_ACCESS_READ_ONLY, text::wide(json).c_str()));
        }
        if (!ok)
            dbg::print("[web] shared buffer of %zu bytes failed", bytes.size());
        if (buf)
            buf->Release();
        if (view)
            view->Release();
        if (env)
            env->Release();
    }
}
