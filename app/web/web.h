#pragma once

#include <functional>

using page_fn_t = std::function<void(bool ok, const std::string& text)>;

namespace web {
    void fetch_page(const std::wstring& url, page_fn_t done, const std::string& js = "");
    void eval_page(const std::wstring& url, const std::string& js, page_fn_t done);
    bool start(const std::wstring& profile_dir, const std::wstring& devtools_port);
    bool init(HWND hwnd, const std::wstring& dev_url, const std::wstring& data_dir);
    bool runtime();
    void cleanup();
    void resize();
    void away(bool on);
    bool mouse(UINT msg, WPARAM wp, LPARAM lp);
    bool cursor();
    int hit(POINT client);
    void focus();
    void steam_session();
    void site_reload(const std::string& name);
    void site_go(const std::string& name, int delta);
    void site_warm(const std::string& name, bool anon);
    void site_lang(const std::string& lang);
    void site_sign_out(const std::string& name);
    void site_message(const std::string& name, const std::string& msg);
    void faceit_live();
    void faceit_join(const std::string& ip, const std::string& port);
    bool faceit_room(const std::string& id, bool watch);
    void faceit_demo(const std::string& id, std::function<void(bool)> done);
    void site(const std::string& name, bool on, bool anon, const std::string& login, int x, int y, int w, int h);
    void post(const std::string& json);
    void post_buffer(const std::string& bytes, const std::string& json);
    void screenshot(const std::wstring& path, const std::wstring& page, UINT delay_ms);
}
