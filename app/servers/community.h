#pragma once

namespace community {
    void init(const std::wstring& data_dir);
    void cleanup();
    void refresh();
    void add(const std::string& text);
    void remove(const std::string& addr);
    void import_steam();
    void probe(const std::vector<std::string>& addrs);
    void history();
    void join(const std::string& addr, const std::string& name);
}
