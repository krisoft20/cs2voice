#pragma once

struct ICoreWebView2;

namespace extensions {
    void init(const std::wstring& data_dir);
    void attach(ICoreWebView2* view);
    void cleanup();
    void sync();
    void set(bool on);
    void state();
}
