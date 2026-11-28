#pragma once

namespace backup {
    void init(const std::wstring& data_dir);
    void cleanup();
    void apply_pending(const std::wstring& data_dir);

    std::string sizes_json();

    struct peek_t {
        bool encrypted = false;
        std::string hint;
    };
    bool peek(const std::wstring& path, peek_t& out, std::string& err);

    void start_export(const std::wstring& to, bool clips, bool replays, const std::string& password, const std::string& hint);
    void start_open(const std::wstring& from, const std::string& password);
    void start_import(const std::wstring& from, const std::string& password, bool results, bool clips, bool replays);
    void cancel();
}
