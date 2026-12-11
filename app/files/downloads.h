#pragma once

namespace downloads {
    void init(const std::wstring& data_dir);
    void cleanup();
    std::string folder();
    void set(bool steam, bool faceit);
    void check();
    void fetch_faceit(const std::string& id);
    bool page_demo(const std::string& url);
}
