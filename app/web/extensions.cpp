#include "pch.h"

#include <filesystem>
#include <functional>
#include <shlobj.h>
#include <thread>
#include <wrl.h>

#include "WebView2.h"
#include "dbg.h"
#include "json/json.h"
#include "platform/files.h"
#include "platform/window.h"
#include "text.h"
#include "web/extensions.h"
#include "web/web.h"

using Microsoft::WRL::Callback;
namespace fs = std::filesystem;

namespace extensions {
    struct browser_t {
        const char* name;
        const wchar_t* data;
    };

    struct found_t {
        std::string browser;
        fs::path dir;
        std::wstring version;
    };

    const wchar_t* REPEEK_ID = L"mokknliiomknodkdmpcellamkopbdmao";
    const browser_t BROWSERS[] = {
        { "Chrome", L"Google\\Chrome\\User Data" },
        { "Edge", L"Microsoft\\Edge\\User Data" },
        { "Brave", L"BraveSoftware\\Brave-Browser\\User Data" },
    };
    const wchar_t SKIP_PREFIX = L'_'; // _metadata = chrome's signatures, webview2 refuses names starting with _
    const char* CHOICE_ON = "on";
    const char* CHOICE_OFF = "off";

    fs::path g_root;
    fs::path g_choice_path;
    std::string g_choice;
    ICoreWebView2Profile7* g_profile = nullptr;
    bool g_busy = false;

    std::vector<int> parts(const std::wstring& v) {
        std::vector<int> out;
        size_t i = 0;
        while (i < v.size() && iswdigit(v[i])) {
            out.push_back(_wtoi(v.c_str() + i));
            size_t dot = v.find(L'.', i);
            if (dot == std::wstring::npos)
                break;

            i = dot + 1;
        }
        return out;
    }

    std::string shown(const std::wstring& v) {
        return text::utf8(v.substr(0, v.find(L'_')));
    }

    found_t find() {
        found_t best;
        PWSTR base = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base)))
            return best;

        fs::path local = base;
        CoTaskMemFree(base);
        for (const browser_t& b : BROWSERS) {
            std::error_code ec;
            for (const fs::directory_entry& profile : fs::directory_iterator(local / b.data, ec)) {
                std::error_code ec2;
                for (const fs::directory_entry& ver : fs::directory_iterator(profile.path() / L"Extensions" / REPEEK_ID, ec2)) {
                    std::wstring v = ver.path().filename().wstring();
                    if (fs::exists(ver.path() / L"manifest.json") && (best.dir.empty() || parts(v) > parts(best.version)))
                        best = { b.name, ver.path(), v };
                }
            }
        }
        return best;
    }

    std::wstring ours() {
        std::wstring best;
        std::error_code ec;
        for (const fs::directory_entry& e : fs::directory_iterator(g_root, ec)) {
            std::wstring v = e.path().filename().wstring();
            if (e.is_directory() && !parts(v).empty() && (best.empty() || parts(v) > parts(best)))
                best = v;
        }
        return best;
    }

    bool copy_in(const found_t& src) {
        fs::path tmp = g_root / (src.version + L".part");
        std::error_code ec;
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp, ec);
        for (const fs::directory_entry& e : fs::directory_iterator(src.dir, ec)) {
            std::wstring name = e.path().filename().wstring();
            if (name.empty() || name[0] == SKIP_PREFIX)
                continue;

            fs::copy(e.path(), tmp / name, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
            if (ec)
                break;
        }

        if (!ec)
            fs::rename(tmp, g_root / src.version, ec);
        if (ec) {
            dbg::print("[repeek] copy failed %s", ec.message().c_str());
            fs::remove_all(tmp, ec);
            return false;
        }

        dbg::print("[repeek] copied %s from %s", shown(src.version).c_str(), src.browser.c_str());
        return true;
    }

    void drop_old(const std::wstring& keep) {
        std::error_code ec;
        for (const fs::directory_entry& e : fs::directory_iterator(g_root, ec)) {
            std::error_code ec2;
            if (e.path().filename().wstring() != keep)
                fs::remove_all(e.path(), ec2);
        }
    }

    void find_loaded(std::function<void(ICoreWebView2BrowserExtension*)> then) {
        HRESULT hr = g_profile->GetBrowserExtensions(Callback<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>([then](HRESULT r, ICoreWebView2BrowserExtensionList* list) -> HRESULT {
                                                         ICoreWebView2BrowserExtension* hit = nullptr;
                                                         UINT n = 0;
                                                         if (SUCCEEDED(r) && list)
                                                             list->get_Count(&n);

                                                         for (UINT i = 0; i < n && !hit; i++) {
                                                             ICoreWebView2BrowserExtension* e = nullptr;
                                                             LPWSTR id = nullptr;
                                                             if (FAILED(list->GetValueAtIndex(i, &e)) || !e)
                                                                 continue;

                                                             e->get_Id(&id);
                                                             if (id && wcscmp(id, REPEEK_ID) == 0)
                                                                 hit = e;
                                                             else
                                                                 e->Release();
                                                             CoTaskMemFree(id);
                                                         }

                                                         then(hit);
                                                         if (hit)
                                                             hit->Release();
                                                         return S_OK;
                                                     }).Get());
        if (FAILED(hr)) {
            dbg::print("[repeek] list failed 0x%08lx", hr);
            then(nullptr);
        }
    }

    void unload_then(ICoreWebView2BrowserExtension* e, std::function<void()> then) {
        if (!e)
            return then();

        HRESULT hr = e->Remove(Callback<ICoreWebView2BrowserExtensionRemoveCompletedHandler>([then](HRESULT r) -> HRESULT {
                                   dbg::print("[repeek] unload 0x%08lx", r);
                                   then();
                                   return S_OK;
                               }).Get());
        if (FAILED(hr))
            then();
    }

    void load(const std::wstring& version) {
        fs::path dir = g_root / version;
        HRESULT hr = g_profile->AddBrowserExtension(dir.c_str(), Callback<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>([version](HRESULT r, ICoreWebView2BrowserExtension*) -> HRESULT {
                                                        dbg::print("[repeek] load %s %s 0x%08lx", shown(version).c_str(), SUCCEEDED(r) ? "ok" : "failed", r);
                                                        if (SUCCEEDED(r))
                                                            drop_old(version);
                                                        g_busy = false;
                                                        state();
                                                        return S_OK;
                                                    }).Get());
        if (FAILED(hr)) {
            dbg::print("[repeek] load call failed 0x%08lx", hr);
            g_busy = false;
        }
    }

    void save_choice() {
        std::error_code ec;
        fs::create_directories(g_root, ec);
        FILE* f = _wfopen(g_choice_path.c_str(), L"wb");
        if (!f)
            return;

        fputs(g_choice.c_str(), f);
        fclose(f);
    }

    void init(const std::wstring& data_dir) {
        g_root = fs::path(data_dir) / L"extensions" / REPEEK_ID;
        g_choice_path = fs::path(data_dir) / L"extensions" / L"repeek.txt";
        FILE* f = _wfopen(g_choice_path.c_str(), L"rb");
        if (!f)
            return;

        char buf[16] = {};
        fgets(buf, sizeof(buf), f);
        fclose(f);
        g_choice = buf;
        files::chomp(g_choice);
    }

    void attach(ICoreWebView2* view) {
        ICoreWebView2_13* v13 = nullptr;
        ICoreWebView2Profile* profile = nullptr;
        if (g_profile || !view || FAILED(view->QueryInterface(IID_PPV_ARGS(&v13))))
            return;

        if (SUCCEEDED(v13->get_Profile(&profile)))
            profile->QueryInterface(IID_PPV_ARGS(&g_profile));
        if (profile)
            profile->Release();
        v13->Release();
        sync();
    }

    void cleanup() {
        if (g_profile)
            g_profile->Release();
        g_profile = nullptr;
    }

    void use(bool fresh, const std::wstring& have) {
        if (!g_profile || have.empty()) {
            g_busy = false;
            return state();
        }

        find_loaded([fresh, have](ICoreWebView2BrowserExtension* e) {
            if (e && !fresh) {
                g_busy = false;
                return;
            }

            unload_then(e, [have] { load(have); });
        });
    }

    void sync() {
        if (!g_profile || g_busy || g_choice != CHOICE_ON)
            return;

        g_busy = true;
        std::thread([] {
            found_t src = find();
            std::wstring have = ours();
            bool fresh = !src.dir.empty() && (have.empty() || parts(src.version) > parts(have)) && copy_in(src);
            if (fresh)
                have = src.version;
            window::on_ui([fresh, have] { use(fresh, have); });
        }).detach();
    }

    void set(bool on) {
        g_choice = on ? CHOICE_ON : CHOICE_OFF;
        save_choice();
        dbg::print("[repeek] turned %s", g_choice.c_str());
        state();
        if (on)
            return sync();

        if (!g_profile)
            return;

        find_loaded([](ICoreWebView2BrowserExtension* e) {
            unload_then(e, [] {
                drop_old(L"");
                state();
            });
        });
    }

    void state() {
        found_t src = find();
        std::wstring have = ours();
        web::post("{\"type\":\"repeek\",\"choice\":\"" + json::escape(g_choice) + "\",\"browser\":\"" + src.browser + "\",\"version\":\"" + shown(have) + "\"}");
    }
}
