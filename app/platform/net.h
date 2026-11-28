#pragma once

#include <functional>

namespace net {
    typedef void (*progress_fn_t)(uint64_t done, uint64_t total, void* user);

    typedef std::function<bool(const char* data, size_t size)> sink_t;
    bool fetch(const std::wstring& url, const sink_t& sink, const wchar_t* headers = nullptr, progress_fn_t progress = nullptr, void* user = nullptr, bool compressed = false);
    bool get(const std::wstring& url, std::string& body, const wchar_t* headers = nullptr, progress_fn_t progress = nullptr, void* user = nullptr, bool compressed = false);
    std::string sha256(const std::string& bytes);
}
