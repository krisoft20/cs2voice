#include "pch.h"

#include <windows.h>

#include <chrono>
#include <cstdio>

#include "store/store.h"
#include "text.h"

namespace {
    using clk = std::chrono::steady_clock;

    double ms(clk::time_point a) {
        return std::chrono::duration<double, std::milli>(clk::now() - a).count();
    }

    const uint8_t K_MATCH = 1;
    const uint8_t K_DETAIL = 2;
    const uint8_t K_EVENTS = 3;
    const uint64_t ME = 76561198000000001ull;

#pragma pack(push, 1)
    struct player_t {
        uint64_t steamid;
        char name[32];
        uint32_t stats[65];
    };
    struct match_t {
        uint64_t date;
        char map[24];
        uint8_t score[2];
        uint8_t mode;
        uint8_t count;
        uint8_t extra[960];
        player_t players[10];
    };
#pragma pack(pop)

    uint64_t mix(uint64_t x) {
        x += 0x9e3779b97f4a7c15ull;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    }

    uint64_t match_id(uint32_t i) {
        return mix(i + 1000000);
    }

    match_t make_match(uint32_t i, uint32_t salt) {
        match_t m = {};
        uint64_t r = mix(i * 31 + salt);
        m.date = 1700000000 + i * 3600ull;
        snprintf(m.map, sizeof(m.map), "de_map%u", (unsigned)(r % 9));
        m.score[0] = 13;
        m.score[1] = (uint8_t)(r % 13);
        m.mode = (uint8_t)(r % 3);
        m.count = 10;
        for (int k = 0; k < (int)sizeof(m.extra); k++)
            m.extra[k] = (uint8_t)mix(r + k);
        for (int p = 0; p < 10; p++) {
            uint64_t q = mix(r + 1000 + p);
            uint64_t sid = p == 0 ? ME : (q % 100 < 30 ? 76561198100000000ull + q % 300 : 76561199000000000ull + q % 50000);
            m.players[p].steamid = sid;
            snprintf(m.players[p].name, sizeof(m.players[p].name), "player_%llu", (unsigned long long)(sid % 100000));
            for (int s = 0; s < 65; s++)
                m.players[p].stats[s] = (uint32_t)mix(q + s + salt) % 1000;
        }
        return m;
    }

    std::string make_blob(uint64_t seed, size_t size) {
        std::string s(size, '\0');
        uint64_t x = seed;
        for (size_t i = 0; i + 8 <= size; i += 8) {
            x = mix(x);
            uint64_t v = (i / 8) & 1 ? x : (x & 0x00ff00ff00ff00ffull);
            memcpy(s.data() + i, &v, 8);
        }
        return s;
    }

    uint64_t file_size(const std::wstring& p) {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a))
            return 0;
        return ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    }

    double mb(uint64_t b) {
        return b / 1048576.0;
    }

    struct encounters_t {
        std::unordered_map<uint64_t, std::vector<uint64_t>> by_player;
    };

    void build(store::db_t* hot, encounters_t& e) {
        e.by_player.clear();
        store::each(hot, K_MATCH, [&](const store::rec_t& r) {
            const match_t* m = (const match_t*)r.data;
            for (int p = 0; p < m->count && p < 10; p++)
                if (m->players[p].steamid != ME)
                    e.by_player[m->players[p].steamid].push_back(r.id);
        });
    }

    bool open_both(const std::wstring& dir, store::db_t*& hot, store::db_t*& cold, double& t_hot, double& t_cold) {
        std::string err;
        auto t = clk::now();
        hot = store::open(dir + L"\\matches.db", true, err);
        t_hot = ms(t);
        if (!hot) {
            printf("open hot failed: %s\n", err.c_str());
            return false;
        }
        t = clk::now();
        cold = store::open(dir + L"\\details.db", false, err);
        t_cold = ms(t);
        if (!cold) {
            printf("open cold failed: %s\n", err.c_str());
            return false;
        }
        return true;
    }

    bool check_some(store::db_t* hot, store::db_t* cold, uint32_t n, uint32_t salt_hot, uint32_t salt_cold, size_t detail, int samples) {
        std::string got;
        for (int k = 0; k < samples; k++) {
            uint32_t i = (uint32_t)(mix(k + 77) % n);
            match_t want = make_match(i, salt_hot);
            if (!store::get(hot, match_id(i), K_MATCH, got) || got.size() != sizeof(want) || memcmp(got.data(), &want, sizeof(want)) != 0) {
                printf("  MISMATCH hot record %u\n", i);
                return false;
            }
            if (!store::get(cold, match_id(i), K_DETAIL, got) || got != make_blob(match_id(i) ^ salt_cold, detail)) {
                printf("  MISMATCH detail record %u\n", i);
                return false;
            }
        }
        return true;
    }
}

int store_bench(int argc, char** argv) {
    if (argc < 3) {
        printf("usage: bench store <dir> [matches] [detail KB] [events KB]\n");
        return 2;
    }
    std::wstring dir = text::wide(argv[2]);
    uint32_t n = argc > 3 ? (uint32_t)atoi(argv[3]) : 10000;
    size_t detail = (argc > 4 ? (size_t)atoi(argv[4]) : 60) * 1024;
    size_t events = (argc > 5 ? (size_t)atoi(argv[5]) : 150) * 1024;
    CreateDirectoryW(dir.c_str(), nullptr);
    for (const wchar_t* f : {L"\\matches.db", L"\\details.db", L"\\matches.db.bad", L"\\details.db.bad", L"\\broken.db", L"\\broken.db.bad", L"\\matches.db.idx", L"\\details.db.idx"})
        DeleteFileW((dir + f).c_str());
    printf("store bench: %u matches, hot record %zu B, detail %zu KB, events %zu KB\n", n, sizeof(match_t), detail / 1024, events / 1024);

    std::string err;
    store::db_t* hot = store::open(dir + L"\\matches.db", true, err);
    store::db_t* cold = store::open(dir + L"\\details.db", false, err);
    if (!hot || !cold) {
        printf("open failed: %s\n", err.c_str());
        return 1;
    }

    auto t = clk::now();
    double t_hot_put = 0;
    for (uint32_t i = 0; i < n; i++) {
        match_t m = make_match(i, 0);
        auto a = clk::now();
        store::put(hot, match_id(i), K_MATCH, 1, &m, sizeof(m));
        t_hot_put += ms(a);
        std::string d = make_blob(match_id(i), detail);
        store::put(cold, match_id(i), K_DETAIL, 1, d.data(), (uint32_t)d.size());
        std::string e = make_blob(match_id(i) * 3, events);
        store::put(cold, match_id(i), K_EVENTS, 1, e.data(), (uint32_t)e.size());
    }
    store::flush(hot);
    store::flush(cold);
    printf("write all:          %8.0f ms total, adding one match (hot part) %.3f ms avg\n", ms(t), t_hot_put / n);
    {
        match_t m = make_match(n, 0);
        std::string d = make_blob(match_id(n), detail), e = make_blob(match_id(n) * 3, events);
        auto a = clk::now();
        store::put(hot, match_id(n), K_MATCH, 1, &m, sizeof(m));
        store::put(cold, match_id(n), K_DETAIL, 1, d.data(), (uint32_t)d.size());
        store::put(cold, match_id(n), K_EVENTS, 1, e.data(), (uint32_t)e.size());
        store::flush(hot);
        store::flush(cold);
        printf("add one match+flush:%8.1f ms (all three records, written through to disk)\n", ms(a));
        store::remove(hot, match_id(n), K_MATCH);
        store::remove(cold, match_id(n), K_DETAIL);
        store::remove(cold, match_id(n), K_EVENTS);
    }
    store::close(hot);
    store::close(cold);
    printf("files:              matches.db %.1f MB, details.db %.1f MB\n", mb(file_size(dir + L"\\matches.db")), mb(file_size(dir + L"\\details.db")));

    double t_hot, t_cold;
    if (!open_both(dir, hot, cold, t_hot, t_cold))
        return 1;
    printf("open hot (load+crc):%8.1f ms, %llu records\n", t_hot, (unsigned long long)store::info(hot).records);
    printf("open cold (index):  %8.1f ms, %llu records\n", t_cold, (unsigned long long)store::info(cold).records);

    encounters_t enc;
    t = clk::now();
    build(hot, enc);
    printf("encounter index:    %8.1f ms, %zu players\n", ms(t), enc.by_player.size());

    std::vector<uint64_t> ids;
    for (const auto& [sid, list] : enc.by_player)
        ids.push_back(sid);
    size_t total = 0;
    t = clk::now();
    const int Q = 100000;
    for (int k = 0; k < Q; k++) {
        auto it = enc.by_player.find(ids[mix(k) % ids.size()]);
        total += it->second.size();
    }
    printf("encounter lookup:   %8.4f us each (%d lookups, %zu matches found)\n", ms(t) * 1000 / Q, Q, total);
    size_t most = 0;
    for (const auto& [sid, list] : enc.by_player)
        most = std::max(most, list.size());
    printf("                    most frequent teammate in %zu matches\n", most);

    std::string got;
    t = clk::now();
    const int R = 200;
    for (int k = 0; k < R; k++) {
        uint32_t i = (uint32_t)(mix(k + 5) % n);
        store::get(hot, match_id(i), K_MATCH, got);
        store::get(cold, match_id(i), K_DETAIL, got);
    }
    printf("open one match:     %8.3f ms each (summary + detail with crc)\n", ms(t) / R);
    t = clk::now();
    for (int k = 0; k < R; k++)
        store::get(cold, match_id((uint32_t)(mix(k + 9) % n)), K_EVENTS, got);
    printf("read event log:     %8.3f ms each\n", ms(t) / R);
    if (!check_some(hot, cold, n, 0, 0, detail, 500))
        return 1;
    printf("content check:      500 random matches byte for byte equal\n");

    t = clk::now();
    uint32_t bumped = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (mix(i + 3) % 10 >= 3)
            continue;
        match_t m = make_match(i, 1);
        store::put(hot, match_id(i), K_MATCH, 2, &m, sizeof(m));
        std::string d = make_blob(match_id(i) ^ 1, detail);
        store::put(cold, match_id(i), K_DETAIL, 2, d.data(), (uint32_t)d.size());
        bumped++;
    }
    store::flush(hot);
    store::flush(cold);
    printf("recalc %u matches:  %8.0f ms, dead hot %.1f MB, dead cold %.1f MB\n", bumped, ms(t), mb(store::info(hot).dead_bytes), mb(store::info(cold).dead_bytes));
    t = clk::now();
    if (!store::compact(hot, err)) {
        printf("compact hot failed: %s\n", err.c_str());
        return 1;
    }
    printf("compact hot:        %8.1f ms -> %.1f MB\n", ms(t), mb(store::info(hot).file_bytes));
    t = clk::now();
    if (!store::compact(cold, err)) {
        printf("compact cold failed: %s\n", err.c_str());
        return 1;
    }
    printf("compact cold:       %8.1f ms -> %.1f MB\n", ms(t), mb(store::info(cold).file_bytes));
    for (int k = 0; k < 300; k++) {
        uint32_t i = (uint32_t)(mix(k + 11) % n);
        bool b = mix(i + 3) % 10 < 3;
        match_t want = make_match(i, b ? 1 : 0);
        uint16_t v = 0;
        if (!store::get(hot, match_id(i), K_MATCH, got, &v) || memcmp(got.data(), &want, sizeof(want)) != 0 || v != (b ? 2 : 1) ||
            !store::get(cold, match_id(i), K_DETAIL, got) || got != make_blob(b ? match_id(i) ^ 1 : match_id(i), detail)) {
            printf("  MISMATCH after compaction, match %u\n", i);
            return 1;
        }
    }
    printf("after compaction:   300 random matches equal, versions right\n");
    store::close(hot);
    store::close(cold);
    if (!open_both(dir, hot, cold, t_hot, t_cold))
        return 1;
    printf("reopen:             hot %.1f ms, cold %.1f ms\n", t_hot, t_cold);
    store::close(hot);
    store::close(cold);

    {
        std::wstring cp = dir + L"\\details.db", idx = cp + L".idx", saved = idx + L".old";
        CopyFileW(idx.c_str(), saved.c_str(), FALSE);
        store::db_t* c = store::open(cp, false, err);
        for (uint32_t i = n; i < n + 10; i++) {
            std::string d = make_blob(match_id(i), detail);
            store::put(c, match_id(i), K_DETAIL, 1, d.data(), (uint32_t)d.size());
        }
        store::close(c);
        CopyFileW(saved.c_str(), idx.c_str(), FALSE);
        c = store::open(cp, false, err);
        int found = 0;
        for (uint32_t i = n; i < n + 10; i++)
            found += store::get(c, match_id(i), K_DETAIL, got) && got == make_blob(match_id(i), detail);
        printf("stale index:        %d of 10 records written after it found, %llu records\n", found, (unsigned long long)store::info(c).records);
        for (uint32_t i = n; i < n + 10; i++)
            store::remove(c, match_id(i), K_DETAIL);
        CopyFileW(idx.c_str(), saved.c_str(), FALSE);
        if (!store::compact(c, err))
            printf("compact failed: %s\n", err.c_str());
        store::close(c);
        CopyFileW(saved.c_str(), idx.c_str(), FALSE);
        auto t3 = clk::now();
        c = store::open(cp, false, err);
        double t_open = ms(t3);
        int ok = 0;
        for (int k = 0; k < 300; k++) {
            uint32_t i = (uint32_t)(mix(k + 13) % n);
            bool bb = mix(i + 3) % 10 < 3;
            ok += store::get(c, match_id(i), K_DETAIL, got) && got == make_blob(bb ? match_id(i) ^ 1 : match_id(i), detail);
        }
        printf("index of old file:  %s, %d of 300 matches read right, open %.1f ms\n", t_open > 10 ? "refused, full walk" : "USED", ok, t_open);
        store::close(c);
        DeleteFileW(saved.c_str());
    }

    std::wstring broken = dir + L"\\broken.db";
    CopyFileW((dir + L"\\matches.db").c_str(), broken.c_str(), FALSE);
    {
        HANDLE f = CreateFileW(broken.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER len;
        GetFileSizeEx(f, &len);
        LARGE_INTEGER cut;
        cut.QuadPart = len.QuadPart - 100;
        SetFilePointerEx(f, cut, nullptr, FILE_BEGIN);
        SetEndOfFile(f);
        CloseHandle(f);
    }
    store::db_t* b = store::open(broken, true, err);
    store::info_t bi = store::info(b);
    printf("torn last write:    %s, %llu of %u records kept, bad %llu\n", bi.repaired ? "repaired" : "NOT repaired", (unsigned long long)bi.records, n,
           (unsigned long long)bi.bad_records);
    store::close(b);
    b = store::open(broken, true, err);
    printf("  reopen after fix: %llu records, repaired again: %s\n", (unsigned long long)store::info(b).records, store::info(b).repaired ? "yes" : "no");
    store::close(b);
    CopyFileW((dir + L"\\matches.db").c_str(), broken.c_str(), FALSE);
    {
        HANDLE f = CreateFileW(broken.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER len;
        GetFileSizeEx(f, &len);
        OVERLAPPED o = {};
        uint64_t at = (uint64_t)len.QuadPart / 2;
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        uint8_t byte = 0;
        DWORD io = 0;
        ReadFile(f, &byte, 1, &io, &o);
        byte ^= 0x40;
        WriteFile(f, &byte, 1, &io, &o);
        CloseHandle(f);
    }
    b = store::open(broken, true, err);
    bi = store::info(b);
    printf("flipped payload:    %s, %llu of %u records kept, copy kept as broken.db.bad: %s\n", bi.repaired ? "caught" : "NOT caught", (unsigned long long)bi.records, n,
           GetFileAttributesW((broken + L".bad").c_str()) != INVALID_FILE_ATTRIBUTES ? "yes" : "no");
    store::close(b);
    auto t2 = clk::now();
    b = store::open(broken, true, err);
    printf("  reopen after fix: %llu records, repaired again: %s, %.1f ms\n", (unsigned long long)store::info(b).records, store::info(b).repaired ? "yes" : "no", ms(t2));
    store::close(b);

    CopyFileW((dir + L"\\matches.db").c_str(), broken.c_str(), FALSE);
    {
        HANDLE f = CreateFileW(broken.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        uint64_t at = 16 + (uint64_t)(n / 3) * (24 + sizeof(match_t)) + 4 + 3;
        OVERLAPPED o = {};
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        uint8_t byte = 0x7f;
        DWORD io = 0;
        WriteFile(f, &byte, 1, &io, &o);
        CloseHandle(f);
    }
    t2 = clk::now();
    b = store::open(broken, true, err);
    bi = store::info(b);
    printf("broken header:      %s, %llu of %u records kept, %.1f ms\n", bi.repaired ? "caught" : "NOT caught", (unsigned long long)bi.records, n, ms(t2));
    store::close(b);
    std::string scratch;
    b = store::open(broken, true, err);
    int same = 0;
    for (uint32_t i = 0; i < n; i++) {
        bool bb = mix(i + 3) % 10 < 3;
        match_t want = make_match(i, bb ? 1 : 0);
        if (store::get(b, match_id(i), K_MATCH, scratch) && memcmp(scratch.data(), &want, sizeof(want)) == 0)
            same++;
    }
    printf("  kept records equal to originals: %d\n", same);
    store::close(b);
    return 0;
}

int dbdump(int argc, char** argv) {
    if (argc < 4)
        return 2;
    std::string err;
    store::db_t* db = store::open(text::wide(argv[2]), false, err);
    if (!db) {
        printf("open failed: %s\n", err.c_str());
        return 1;
    }
    std::vector<std::string> lines;
    store::each(db, 1, [&](const store::rec_t& r) { lines.emplace_back((const char*)r.data, r.size); });
    store::info_t i = store::info(db);
    store::close(db);
    std::sort(lines.begin(), lines.end());
    FILE* f = fopen(argv[3], "wb");
    for (const std::string& l : lines)
        fprintf(f, "%s\n", l.c_str());
    fclose(f);
    printf("%zu records, file %llu bytes, dead %llu, bad %llu\n", lines.size(), (unsigned long long)i.file_bytes, (unsigned long long)i.dead_bytes,
           (unsigned long long)i.bad_records);
    return 0;
}
