#include "pch.h"

#include <windows.h>
#include <intrin.h>
#include <nmmintrin.h>

#include <deque>
#include <memory>
#include <mutex>

#include "store/store.h"

// store file, format 1
//
// Header, 24 bytes:
//   "cs2vdb\0\0"  u32 format = 1  u32 zero  u64 file id (random, new for every new file)
//
// Records, appended one after another:
//   u32 CRC-32C of the next 20 header bytes + payload  u32 payload size (at most 256 MB)
//   u64 id  u8 kind  u8 flags (1 = deleted)  u16 version  u32 reserved   payload
// The newest record for an (id, kind) wins; a deleted record hides the older ones.
// A damaged record is skipped up to the next record whose CRC checks out. The damaged file is
// first copied to <store>.bad, then rewritten with the valid records; a damaged tail is cut off.
//
// <store>.idx, written on close so the next open can skip reading every record:
//   "cs2vidx1"  u64 end of data  u64 offset of the last record  u32 CRC of that record
//   u32 row count  u64 file id  u64 dead bytes
//   rows: u64 id  u64 offset  u32 size  u16 version  u8 kind  u8 pad
//   u32 CRC-32C of everything above
// The index is refused when its file id or last record CRC differ from the store, or its end lies
// past the end of the file. Records after its end are read the normal way.

namespace store {
    const char MAGIC[8] = {'c', 's', '2', 'v', 'd', 'b', 0, 0};
    const uint32_t FORMAT = 1;
    const uint32_t FILE_HEAD = 24;
    const uint32_t REC_HEAD = 24;
    const uint32_t MAX_PAYLOAD = 256u << 20;
    const uint8_t F_DELETED = 1;

#pragma pack(push, 1)
    struct head_t {
        uint32_t crc;
        uint32_t size;
        uint64_t id;
        uint8_t kind;
        uint8_t flags;
        uint16_t version;
        uint32_t reserved;
    };
#pragma pack(pop)
    static_assert(sizeof(head_t) == REC_HEAD, "record header size");

    struct entry_t {
        uint64_t offset;
        uint32_t size;
        uint16_t version;
        const uint8_t* data;
    };

    struct db_t {
        std::mutex mu;
        std::wstring path;
        HANDLE file = INVALID_HANDLE_VALUE;
        bool load = false;
        uint64_t end = 0;
        uint64_t last = 0;
        uint64_t file_id = 0;
        uint64_t dead = 0;
        uint64_t bad = 0;
        bool repaired = false;
        std::unique_ptr<uint8_t[]> image;
        std::deque<std::string> added;
        std::unordered_map<uint64_t, entry_t> index[256];
    };

    struct table_t {
        uint32_t t[8][256];
        bool hw = false;
        table_t() {
            for (uint32_t i = 0; i < 256; i++) {
                uint32_t c = i;
                for (int k = 0; k < 8; k++)
                    c = c & 1 ? (c >> 1) ^ 0x82f63b78u : c >> 1;
                t[0][i] = c;
            }
            for (uint32_t i = 0; i < 256; i++)
                for (int s = 1; s < 8; s++)
                    t[s][i] = (t[s - 1][i] >> 8) ^ t[0][t[s - 1][i] & 0xff];
            int r[4];
            __cpuid(r, 1);
            hw = (r[2] >> 20) & 1;
        }
    };
    const table_t CRC;

    uint32_t crc32c(uint32_t crc, const void* data, size_t size) {
        const uint8_t* p = (const uint8_t*)data;
        uint64_t c = (uint32_t)~crc;
        if (CRC.hw) {
            for (; size >= 8; size -= 8, p += 8) {
                uint64_t v;
                memcpy(&v, p, 8);
                c = _mm_crc32_u64(c, v);
            }
            for (; size; size--)
                c = _mm_crc32_u8((uint32_t)c, *p++);
            return ~(uint32_t)c;
        }
        uint32_t x = (uint32_t)c;
        for (; size >= 8; size -= 8, p += 8) {
            uint32_t a, b;
            memcpy(&a, p, 4);
            memcpy(&b, p + 4, 4);
            a ^= x;
            x = CRC.t[7][a & 0xff] ^ CRC.t[6][(a >> 8) & 0xff] ^ CRC.t[5][(a >> 16) & 0xff] ^ CRC.t[4][a >> 24] ^ CRC.t[3][b & 0xff] ^
                CRC.t[2][(b >> 8) & 0xff] ^ CRC.t[1][(b >> 16) & 0xff] ^ CRC.t[0][b >> 24];
        }
        for (; size; size--)
            x = (x >> 8) ^ CRC.t[0][(x ^ *p++) & 0xff];
        return ~x;
    }

    uint32_t record_crc(const head_t& h, const void* payload) {
        uint32_t c = crc32c(0, (const uint8_t*)&h + 4, REC_HEAD - 4);
        return crc32c(c, payload, h.size);
    }

    bool read_at(HANDLE f, uint64_t at, void* dst, uint32_t size) {
        OVERLAPPED o = {};
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        DWORD got = 0;
        return ReadFile(f, dst, size, &got, &o) && got == size;
    }

    bool write_at(HANDLE f, uint64_t at, const void* src, uint32_t size) {
        OVERLAPPED o = {};
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        DWORD put = 0;
        return WriteFile(f, src, size, &put, &o) && put == size;
    }

    HANDLE open_file(const std::wstring& path, DWORD flags) {
        return CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, flags, nullptr);
    }

    void account(db_t* db, uint8_t kind, uint64_t id, const entry_t* now) {
        auto& map = db->index[kind];
        auto it = map.find(id);
        if (it != map.end()) {
            db->dead += REC_HEAD + it->second.size;
            if (now)
                it->second = *now;
            else
                map.erase(it);
        } else if (now) {
            map.emplace(id, *now);
        }
    }

    bool sane(const head_t& h, uint64_t at, uint64_t size) {
        return h.size <= MAX_PAYLOAD && at + REC_HEAD + h.size <= size && h.reserved == 0 && h.flags <= F_DELETED;
    }

    bool valid_at(db_t* db, uint64_t at, uint64_t size, head_t& h, std::string& tmp) {
        if (at + REC_HEAD > size)
            return false;
        if (db->load) {
            memcpy(&h, db->image.get() + at, REC_HEAD);
            return sane(h, at, size) && record_crc(h, db->image.get() + at + REC_HEAD) == h.crc;
        }
        if (!read_at(db->file, at, &h, REC_HEAD) || !sane(h, at, size))
            return false;
        tmp.resize(h.size);
        return read_at(db->file, at + REC_HEAD, tmp.data(), h.size) && record_crc(h, tmp.data()) == h.crc;
    }

    uint64_t resync(db_t* db, uint64_t from, uint64_t size) {
        head_t h;
        std::string tmp;
        if (db->load) {
            for (uint64_t p = from + 1; p + REC_HEAD <= size; p++)
                if (valid_at(db, p, size, h, tmp))
                    return p;
            return 0;
        }
        const uint32_t WINDOW = 1u << 20;
        std::vector<uint8_t> buf(WINDOW + REC_HEAD);
        for (uint64_t base = from + 1; base + REC_HEAD <= size; base += WINDOW) {
            uint32_t want = (uint32_t)std::min<uint64_t>(WINDOW + REC_HEAD, size - base);
            if (!read_at(db->file, base, buf.data(), want))
                return 0;
            for (uint32_t k = 0; k + REC_HEAD <= want && k < WINDOW; k++) {
                memcpy(&h, buf.data() + k, REC_HEAD);
                if (sane(h, base + k, size) && valid_at(db, base + k, size, h, tmp))
                    return base + k;
            }
        }
        return 0;
    }

    uint64_t scan(db_t* db, uint64_t from, uint64_t size, bool& gap, std::string& err) {
        uint64_t at = from;
        uint64_t good = at;
        head_t h;
        HANDLE map = db->load ? nullptr : CreateFileMappingW(db->file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        const uint8_t* view = map ? (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
        struct unmap_t {
            HANDLE map;
            const uint8_t* view;
            ~unmap_t() {
                if (view)
                    UnmapViewOfFile(view);
                if (map)
                    CloseHandle(map);
            }
        } unmap{map, view};
        while (at + REC_HEAD <= size) {
            const uint8_t* payload = nullptr;
            bool ok;
            if (db->load) {
                memcpy(&h, db->image.get() + at, REC_HEAD);
                payload = db->image.get() + at + REC_HEAD;
                ok = sane(h, at, size) && record_crc(h, payload) == h.crc;
            } else if (view) {
                memcpy(&h, view + at, REC_HEAD);
                ok = sane(h, at, size);
            } else if (!read_at(db->file, at, &h, REC_HEAD)) {
                err = "read failed";
                return good;
            } else {
                ok = sane(h, at, size);
            }
            if (!ok) {
                db->bad++;
                uint64_t next = resync(db, at, size);
                if (!next)
                    return good;
                gap = true;
                at = next;
                continue;
            }
            if (h.flags & F_DELETED) {
                db->dead += REC_HEAD + h.size;
                account(db, h.kind, h.id, nullptr);
            } else {
                entry_t e{at, h.size, h.version, payload};
                account(db, h.kind, h.id, &e);
            }
            db->last = at;
            at += REC_HEAD + h.size;
            good = at;
        }
        if (good != size)
            db->bad++;
        return good;
    }

    const char IDX_MAGIC[8] = {'c', 's', '2', 'v', 'i', 'd', 'x', '1'};

#pragma pack(push, 1)
    struct idx_head_t {
        char magic[8];
        uint64_t end;
        uint64_t last;
        uint32_t last_crc;
        uint32_t count;
        uint64_t file_id;
        uint64_t dead;
    };
    struct idx_row_t {
        uint64_t id;
        uint64_t offset;
        uint32_t size;
        uint16_t version;
        uint8_t kind;
        uint8_t pad;
    };
#pragma pack(pop)

    uint32_t crc_at(db_t* db, uint64_t at) {
        head_t h;
        if (!at || !read_at(db->file, at, &h, REC_HEAD))
            return 0;
        return h.crc;
    }

    void write_index(db_t* db) {
        if (db->load || db->file == INVALID_HANDLE_VALUE)
            return;
        std::string out(sizeof(idx_head_t), '\0');
        idx_head_t ih = {};
        memcpy(ih.magic, IDX_MAGIC, 8);
        ih.end = db->end;
        ih.last = db->last;
        ih.last_crc = crc_at(db, db->last);
        ih.file_id = db->file_id;
        ih.dead = db->dead;
        for (int kind = 0; kind < 256; kind++)
            for (const auto& [id, e] : db->index[kind]) {
                idx_row_t r{id, e.offset, e.size, e.version, (uint8_t)kind, 0};
                out.append((const char*)&r, sizeof(r));
                ih.count++;
            }
        memcpy(out.data(), &ih, sizeof(ih));
        uint32_t crc = crc32c(0, out.data(), out.size());
        out.append((const char*)&crc, 4);
        std::wstring path = db->path + L".idx", tmp = path + L".tmp";
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return;
        bool ok = write_at(f, 0, out.data(), (uint32_t)out.size());
        CloseHandle(f);
        if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            DeleteFileW(tmp.c_str());
    }

    uint64_t read_index(db_t* db, uint64_t size) {
        std::wstring path = db->path + L".idx";
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return FILE_HEAD;
        LARGE_INTEGER len = {};
        GetFileSizeEx(f, &len);
        std::string buf;
        bool ok = len.QuadPart >= (LONGLONG)(sizeof(idx_head_t) + 4) && len.QuadPart < (1ll << 31);
        if (ok) {
            buf.resize((size_t)len.QuadPart);
            ok = read_at(f, 0, buf.data(), (uint32_t)buf.size());
        }
        CloseHandle(f);
        if (!ok)
            return FILE_HEAD;
        uint32_t crc;
        memcpy(&crc, buf.data() + buf.size() - 4, 4);
        idx_head_t ih;
        memcpy(&ih, buf.data(), sizeof(ih));
        size_t rows = (buf.size() - 4 - sizeof(ih)) / sizeof(idx_row_t);
        if (crc32c(0, buf.data(), buf.size() - 4) != crc || memcmp(ih.magic, IDX_MAGIC, 8) != 0 || ih.count != rows || ih.end > size ||
            ih.end < FILE_HEAD || ih.file_id != db->file_id || crc_at(db, ih.last) != ih.last_crc)
            return FILE_HEAD;
        const idx_row_t* r = (const idx_row_t*)(buf.data() + sizeof(ih));
        for (size_t i = 0; i < rows; i++) {
            if (r[i].offset + REC_HEAD + r[i].size > ih.end) {
                for (auto& m : db->index)
                    m.clear();
                return FILE_HEAD;
            }
            db->index[r[i].kind].emplace(r[i].id, entry_t{r[i].offset, r[i].size, r[i].version, nullptr});
        }
        db->dead = ih.dead;
        db->last = ih.last;
        return ih.end;
    }

    uint64_t new_id() {
        LARGE_INTEGER q;
        QueryPerformanceCounter(&q);
        uint64_t x = (uint64_t)q.QuadPart ^ __rdtsc() ^ ((uint64_t)GetCurrentProcessId() << 32);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33;
        x *= 0xc4ceb9fe1a85ec53ull;
        return x ^ (x >> 33);
    }

    bool write_head(HANDLE f, uint64_t id) {
        uint8_t head[FILE_HEAD] = {};
        memcpy(head + 16, &id, 8);
        memcpy(head, MAGIC, 8);
        memcpy(head + 8, &FORMAT, 4);
        return write_at(f, 0, head, FILE_HEAD);
    }

    db_t* open(const std::wstring& path, bool load, std::string& err) {
        auto db = std::make_unique<db_t>();
        db->path = path;
        db->load = load;
        db->file = open_file(path, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN);
        if (db->file == INVALID_HANDLE_VALUE) {
            err = "cant open " + std::to_string(GetLastError());
            return nullptr;
        }
        LARGE_INTEGER len = {};
        GetFileSizeEx(db->file, &len);
        uint64_t size = (uint64_t)len.QuadPart;
        if (size == 0) {
            db->file_id = new_id();
            if (!write_head(db->file, db->file_id)) {
                err = "cant write header";
                close(db.release());
                return nullptr;
            }
            db->end = FILE_HEAD;
            return db.release();
        }
        uint8_t head[FILE_HEAD] = {};
        if (size < FILE_HEAD || !read_at(db->file, 0, head, FILE_HEAD) || memcmp(head, MAGIC, 8) != 0) {
            err = "not a store file";
            close(db.release());
            return nullptr;
        }
        uint32_t format;
        memcpy(&format, head + 8, 4);
        memcpy(&db->file_id, head + 16, 8);
        if (format != FORMAT) {
            err = "unknown store format";
            close(db.release());
            return nullptr;
        }
        if (load) {
            if (size > (uint64_t)SIZE_MAX / 2) {
                err = "store too large";
                close(db.release());
                return nullptr;
            }
            db->image.reset(new uint8_t[(size_t)size]);
            uint64_t at = 0;
            while (at < size) {
                uint32_t part = (uint32_t)std::min<uint64_t>(size - at, 64u << 20);
                if (!read_at(db->file, at, db->image.get() + at, part)) {
                    err = "read failed";
                    close(db.release());
                    return nullptr;
                }
                at += part;
            }
        }
        bool gap = false;
        uint64_t from = load ? FILE_HEAD : read_index(db.get(), size);
        uint64_t good = scan(db.get(), from, size, gap, err);
        if (!err.empty()) {
            close(db.release());
            return nullptr;
        }
        db->end = good;
        if (good != size || gap) {
            std::wstring keep = path + L".bad";
            CopyFileW(path.c_str(), keep.c_str(), FALSE);
            LARGE_INTEGER cut;
            cut.QuadPart = (LONGLONG)good;
            SetFilePointerEx(db->file, cut, nullptr, FILE_BEGIN);
            SetEndOfFile(db->file);
            FlushFileBuffers(db->file);
            db->repaired = true;
            std::string why;
            if (gap)
                compact(db.get(), why);
        }
        return db.release();
    }

    void close(db_t* db) {
        if (!db)
            return;
        write_index(db);
        if (db->file != INVALID_HANDLE_VALUE)
            CloseHandle(db->file);
        delete db;
    }

    bool append(db_t* db, uint64_t id, uint8_t kind, uint16_t version, uint8_t flags, const void* data, uint32_t size) {
        if (size > MAX_PAYLOAD)
            return false;
        head_t h{0, size, id, kind, flags, version, 0};
        h.crc = record_crc(h, data);
        std::string rec;
        rec.resize(REC_HEAD + size);
        memcpy(rec.data(), &h, REC_HEAD);
        if (size)
            memcpy(rec.data() + REC_HEAD, data, size);
        uint64_t at = db->end;
        if (!write_at(db->file, at, rec.data(), (uint32_t)rec.size()))
            return false;
        db->last = at;
        db->end += rec.size();
        if (flags & F_DELETED) {
            db->dead += rec.size();
            account(db, kind, id, nullptr);
            return true;
        }
        const uint8_t* mem = nullptr;
        if (db->load) {
            db->added.emplace_back(std::move(rec));
            mem = (const uint8_t*)db->added.back().data() + REC_HEAD;
        }
        entry_t e{at, size, version, mem};
        account(db, kind, id, &e);
        return true;
    }

    bool put(db_t* db, uint64_t id, uint8_t kind, uint16_t version, const void* data, uint32_t size) {
        std::lock_guard<std::mutex> lock(db->mu);
        return append(db, id, kind, version, 0, data, size);
    }

    bool remove(db_t* db, uint64_t id, uint8_t kind) {
        std::lock_guard<std::mutex> lock(db->mu);
        if (!db->index[kind].count(id))
            return true;
        return append(db, id, kind, 0, F_DELETED, nullptr, 0);
    }

    bool has(db_t* db, uint64_t id, uint8_t kind, uint16_t* version) {
        std::lock_guard<std::mutex> lock(db->mu);
        auto it = db->index[kind].find(id);
        if (it == db->index[kind].end())
            return false;
        if (version)
            *version = it->second.version;
        return true;
    }

    bool get(db_t* db, uint64_t id, uint8_t kind, std::string& out, uint16_t* version) {
        std::lock_guard<std::mutex> lock(db->mu);
        auto it = db->index[kind].find(id);
        if (it == db->index[kind].end())
            return false;
        const entry_t& e = it->second;
        if (version)
            *version = e.version;
        if (e.data) {
            out.assign((const char*)e.data, e.size);
            return true;
        }
        std::string rec;
        rec.resize(REC_HEAD + e.size);
        if (!read_at(db->file, e.offset, rec.data(), (uint32_t)rec.size()))
            return false;
        head_t h;
        memcpy(&h, rec.data(), REC_HEAD);
        if (h.size != e.size || h.id != id || h.kind != kind || record_crc(h, rec.data() + REC_HEAD) != h.crc) {
            db->bad++;
            return false;
        }
        out.assign(rec.data() + REC_HEAD, e.size);
        return true;
    }

    void each(db_t* db, uint8_t kind, const std::function<void(const rec_t&)>& fn) {
        std::lock_guard<std::mutex> lock(db->mu);
        if (db->load) {
            for (const auto& [id, e] : db->index[kind])
                fn({id, kind, e.version, e.data, e.size});
            return;
        }
        std::vector<std::pair<uint64_t, const entry_t*>> order;
        for (const auto& [id, e] : db->index[kind])
            order.push_back({id, &e});
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second->offset < b.second->offset; });
        std::string rec;
        for (const auto& [id, e] : order) {
            rec.resize(REC_HEAD + e->size);
            head_t h;
            if (!read_at(db->file, e->offset, rec.data(), (uint32_t)rec.size()))
                continue;
            memcpy(&h, rec.data(), REC_HEAD);
            if (h.id != id || h.kind != kind || record_crc(h, rec.data() + REC_HEAD) != h.crc) {
                db->bad++;
                continue;
            }
            fn({id, kind, e->version, (const uint8_t*)rec.data() + REC_HEAD, e->size});
        }
    }

    bool copy_to(db_t* db, const std::wstring& path, std::string& err) {
        std::lock_guard<std::mutex> lock(db->mu);
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            err = "cant create " + std::to_string(GetLastError());
            return false;
        }
        bool ok = write_head(f, new_id());
        uint64_t at = FILE_HEAD;
        std::string rec;
        for (int kind = 0; kind < 256 && ok; kind++)
            for (const auto& [id, e] : db->index[kind]) {
                rec.resize(REC_HEAD + e.size);
                if (e.data) {
                    head_t h{0, e.size, id, (uint8_t)kind, 0, e.version, 0};
                    h.crc = record_crc(h, e.data);
                    memcpy(rec.data(), &h, REC_HEAD);
                    memcpy(rec.data() + REC_HEAD, e.data, e.size);
                } else if (!read_at(db->file, e.offset, rec.data(), (uint32_t)rec.size())) {
                    ok = false;
                    break;
                }
                head_t h;
                memcpy(&h, rec.data(), REC_HEAD);
                if (record_crc(h, rec.data() + REC_HEAD) != h.crc) {
                    db->bad++;
                    continue;
                }
                ok = write_at(f, at, rec.data(), (uint32_t)rec.size());
                at += rec.size();
            }
        ok = ok && FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) {
            DeleteFileW(path.c_str());
            if (err.empty())
                err = "write failed";
        }
        return ok;
    }

    bool tidy(db_t* db, std::string& err) {
        uint64_t dead, end;
        {
            std::lock_guard<std::mutex> lock(db->mu);
            dead = db->dead;
            end = db->end;
        }
        if (dead < (4u << 20) || dead * 2 < end)
            return true;
        return compact(db, err);
    }

    uint64_t key(const std::string& s) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (unsigned char c : s) {
            h ^= c;
            h *= 0x100000001b3ull;
        }
        return h;
    }

    bool flush(db_t* db) {
        std::lock_guard<std::mutex> lock(db->mu);
        return FlushFileBuffers(db->file) != FALSE;
    }

    bool compact(db_t* db, std::string& err) {
        std::lock_guard<std::mutex> lock(db->mu);
        std::wstring tmp = db->path + L".tmp";
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            err = "cant create temp file";
            return false;
        }
        uint64_t fresh = new_id();
        bool ok = write_head(f, fresh);
        uint64_t at = FILE_HEAD;
        std::vector<std::pair<entry_t*, uint64_t>> moved;
        std::vector<std::pair<uint8_t, uint64_t>> lost;
        std::string buf;
        const size_t BATCH = 8u << 20;
        std::string chunk;
        uint64_t chunk_at = at;
        auto spill = [&]() {
            if (!chunk.empty())
                ok = ok && write_at(f, chunk_at, chunk.data(), (uint32_t)chunk.size());
            chunk_at += chunk.size();
            chunk.clear();
        };
        for (int kind = 0; kind < 256 && ok; kind++)
            for (auto& [id, e] : db->index[kind]) {
                buf.resize(REC_HEAD + e.size);
                if (!read_at(db->file, e.offset, buf.data(), (uint32_t)buf.size())) {
                    ok = false;
                    break;
                }
                head_t h;
                memcpy(&h, buf.data(), REC_HEAD);
                if (record_crc(h, buf.data() + REC_HEAD) != h.crc) {
                    db->bad++;
                    lost.push_back({(uint8_t)kind, id});
                    continue;
                }
                moved.push_back({&e, at});
                at += buf.size();
                chunk += buf;
                if (chunk.size() >= BATCH)
                    spill();
            }
        spill();
        ok = ok && FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) {
            DeleteFileW(tmp.c_str());
            if (err.empty())
                err = "write failed";
            return false;
        }
        CloseHandle(db->file);
        db->file = INVALID_HANDLE_VALUE;
        if (!MoveFileExW(tmp.c_str(), db->path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            err = "cant replace store file";
            DeleteFileW(tmp.c_str());
            db->file = open_file(db->path, FILE_ATTRIBUTE_NORMAL);
            return false;
        }
        db->file = open_file(db->path, FILE_ATTRIBUTE_NORMAL);
        if (db->file == INVALID_HANDLE_VALUE) {
            err = "cant reopen store file";
            return false;
        }
        for (auto& [e, off] : moved)
            e->offset = off;
        for (auto& [kind, id] : lost)
            db->index[kind].erase(id);
        db->end = at;
        db->dead = 0;
        db->file_id = fresh;
        db->last = moved.empty() ? 0 : moved.back().second;
        write_index(db);
        if (db->load) {
            std::unique_ptr<uint8_t[]> image(new uint8_t[(size_t)at]);
            bool read = true;
            for (uint64_t pos = 0; pos < at && read;) {
                uint32_t part = (uint32_t)std::min<uint64_t>(at - pos, 64u << 20);
                read = read_at(db->file, pos, image.get() + pos, part);
                pos += part;
            }
            if (read) {
                for (auto& [e, off] : moved)
                    e->data = image.get() + off + REC_HEAD;
                db->image = std::move(image);
                db->added.clear();
            }
        }
        return true;
    }

    info_t info(db_t* db) {
        std::lock_guard<std::mutex> lock(db->mu);
        info_t i;
        for (const auto& m : db->index)
            i.records += m.size();
        i.file_bytes = db->end;
        i.dead_bytes = db->dead;
        i.bad_records = db->bad;
        i.repaired = db->repaired;
        return i;
    }
}
