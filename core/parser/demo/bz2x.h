// bz2x - a bzip2 decoder written from scratch for cs2voice (MIT, see zstdx.h)

#pragma once

#include <functional>

namespace bz2x {
    typedef std::function<bool(const char* data, size_t size)> sink_t;

    bool is_bz2(const uint8_t* p, size_t n);
    bool decompress(const uint8_t* src, size_t n, const sink_t& sink, std::string& err, int threads = 0);
}
