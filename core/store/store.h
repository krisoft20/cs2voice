#pragma once

#include <functional>

namespace store {
    struct db_t;

    struct rec_t {
        uint64_t id;
        uint8_t kind;
        uint16_t version;
        const uint8_t* data;
        uint32_t size;
    };

    struct info_t {
        uint64_t records = 0;
        uint64_t file_bytes = 0;
        uint64_t dead_bytes = 0;
        uint64_t bad_records = 0;
        bool repaired = false;
    };

    db_t* open(const std::wstring& path, bool load, std::string& err);
    void close(db_t* db);

    bool put(db_t* db, uint64_t id, uint8_t kind, uint16_t version, const void* data, uint32_t size);
    bool remove(db_t* db, uint64_t id, uint8_t kind);
    bool get(db_t* db, uint64_t id, uint8_t kind, std::string& out, uint16_t* version = nullptr);
    bool has(db_t* db, uint64_t id, uint8_t kind, uint16_t* version = nullptr);
    void each(db_t* db, uint8_t kind, const std::function<void(const rec_t&)>& fn);
    bool copy_to(db_t* db, const std::wstring& path, std::string& err);
    bool tidy(db_t* db, std::string& err);
    uint64_t key(const std::string& s);
    bool flush(db_t* db);
    bool compact(db_t* db, std::string& err);
    info_t info(db_t* db);

    uint32_t crc32c(uint32_t crc, const void* data, size_t size);
}
