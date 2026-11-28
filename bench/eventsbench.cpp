#include "pch.h"

#include <chrono>
#include <cstdio>

#include "parser/demo/demo.h"
#include "parser/parser.h"

namespace {
    enum { F_INT, F_UINT, F_FLOAT, F_STRING };

    struct field_t {
        uint8_t type;
        uint64_t bits;
        bool operator==(const field_t& o) const {
            return type == o.type && bits == o.bits;
        }
    };

    struct item_t {
        int id;
        int tick;
        int kind = 0;
        std::vector<field_t> f;
        bool operator==(const item_t& o) const {
            return id == o.id && tick == o.tick && f == o.f;
        }
    };

    const int BULLET = 1 << 20;

    struct log_t {
        std::vector<item_t> items;
        std::vector<std::string> strings;
        std::unordered_map<std::string, uint32_t> string_ids;
        std::map<int, std::string> names;
    };

    void varint(std::string& o, uint64_t v) {
        while (v >= 0x80) {
            o.push_back((char)(v | 0x80));
            v >>= 7;
        }
        o.push_back((char)v);
    }

    bool read_varint(const std::string& s, size_t& at, uint64_t& v) {
        v = 0;
        for (int shift = 0; shift < 64 && at < s.size(); shift += 7) {
            uint8_t b = (uint8_t)s[at++];
            v |= (uint64_t)(b & 0x7f) << shift;
            if (!(b & 0x80))
                return true;
        }
        return false;
    }

    uint64_t zigzag(int64_t v) {
        return ((uint64_t)v << 1) ^ (uint64_t)(v >> 63);
    }

    int64_t unzig(uint64_t v) {
        return (int64_t)(v >> 1) ^ -(int64_t)(v & 1);
    }

    uint64_t fbits(float f) {
        uint32_t u;
        memcpy(&u, &f, 4);
        return u;
    }

    void on_event(parser_t& p, const game_event_t& e, void* user) {
        log_t& l = *(log_t*)user;
        item_t it{e.id, p.tick, e.desc ? (int)e.desc->kind : 0, {}};
        for (const ev_value_t& v : e.vals) {
            switch (v.type) {
            case ev_string: {
                auto s = l.string_ids.find(v.s);
                uint32_t id;
                if (s == l.string_ids.end()) {
                    id = (uint32_t)l.strings.size();
                    l.string_ids.emplace(v.s, id);
                    l.strings.push_back(v.s);
                } else {
                    id = s->second;
                }
                it.f.push_back({F_STRING, id});
                break;
            }
            case ev_float:
                it.f.push_back({F_FLOAT, fbits(v.f)});
                break;
            case ev_uint64:
                it.f.push_back({F_UINT, v.u});
                break;
            default:
                it.f.push_back({F_INT, (uint64_t)v.i});
                break;
            }
        }
        if (e.desc)
            l.names[e.id] = e.desc->name;
        l.items.push_back(std::move(it));
    }

    void on_bullet(parser_t& p, const bullet_t& b, void* user) {
        log_t& l = *(log_t*)user;
        item_t it{BULLET, p.tick, -1, {}};
        it.f.push_back({F_UINT, b.player & 0x3fff});
        it.f.push_back({F_UINT, b.item_def});
        for (float f : {b.origin[0], b.origin[1], b.origin[2], b.pitch, b.yaw, b.inaccuracy, b.recoil_index})
            it.f.push_back({F_FLOAT, fbits(f)});
        it.f.push_back({F_UINT, b.seed});
        l.items.push_back(std::move(it));
        l.names[BULLET] = "(bullet)";
    }

    void put_plain(std::string& o, const field_t& f) {
        switch (f.type) {
        case F_FLOAT: {
            uint32_t u = (uint32_t)f.bits;
            o.append((const char*)&u, 4);
            break;
        }
        case F_INT:
            varint(o, zigzag((int64_t)f.bits));
            break;
        default:
            varint(o, f.bits);
            break;
        }
    }

    std::string encode_v1(const std::vector<item_t>& items, std::map<int, uint64_t>* per) {
        std::string o;
        int last = 0;
        for (const item_t& it : items) {
            size_t before = o.size();
            varint(o, (uint64_t)it.id);
            varint(o, zigzag(it.tick - last));
            last = it.tick;
            for (const field_t& f : it.f)
                put_plain(o, f);
            if (per)
                (*per)[it.id] += o.size() - before;
        }
        return o;
    }

    struct state_t {
        std::unordered_map<std::string, uint32_t> seen;
        std::vector<std::vector<field_t>> table;
        std::unordered_map<uint64_t, std::vector<field_t>> last;
    };

    std::string key_of(const std::vector<field_t>& f) {
        return std::string((const char*)f.data(), f.size() * sizeof(field_t));
    }

    void put_change(std::string& o, const field_t& f, const field_t& prev) {
        switch (f.type) {
        case F_FLOAT:
            varint(o, (f.bits ^ prev.bits) & 0xffffffffu);
            break;
        case F_INT:
            varint(o, zigzag((int64_t)f.bits - (int64_t)prev.bits));
            break;
        default:
            put_plain(o, f);
            break;
        }
    }

    std::string encode_v2(const std::vector<item_t>& items, std::map<int, uint64_t>* per) {
        std::string o;
        int last = 0;
        std::unordered_map<int, state_t> st;
        for (const item_t& it : items) {
            size_t before = o.size();
            varint(o, (uint64_t)it.id);
            varint(o, zigzag(it.tick - last));
            last = it.tick;
            state_t& s = st[it.id];
            std::string key = key_of(it.f);
            auto hit = s.seen.find(key);
            if (hit != s.seen.end()) {
                varint(o, hit->second + 1);
            } else {
                varint(o, 0);
                uint64_t actor = it.f.empty() ? 0 : it.f[0].bits;
                if (!it.f.empty())
                    put_plain(o, it.f[0]);
                auto prev = s.last.find(actor);
                bool have = prev != s.last.end() && prev->second.size() == it.f.size();
                uint64_t mask = 0;
                for (size_t k = 1; k < it.f.size(); k++)
                    if (!have || !(it.f[k] == prev->second[k]))
                        mask |= 1ull << (k - 1);
                varint(o, mask);
                for (size_t k = 1; k < it.f.size(); k++)
                    if (mask & (1ull << (k - 1))) {
                        if (have)
                            put_change(o, it.f[k], prev->second[k]);
                        else
                            put_plain(o, it.f[k]);
                    }
                s.seen.emplace(key, (uint32_t)s.table.size());
                s.table.push_back(it.f);
            }
            if (!it.f.empty())
                s.last[it.f[0].bits] = it.f;
            if (per)
                (*per)[it.id] += o.size() - before;
        }
        return o;
    }

    bool get_plain(const std::string& s, size_t& at, uint8_t type, field_t& f) {
        f.type = type;
        if (type == F_FLOAT) {
            if (at + 4 > s.size())
                return false;
            uint32_t u;
            memcpy(&u, s.data() + at, 4);
            at += 4;
            f.bits = u;
            return true;
        }
        uint64_t v;
        if (!read_varint(s, at, v))
            return false;
        f.bits = type == F_INT ? (uint64_t)unzig(v) : v;
        return true;
    }

    bool get_change(const std::string& s, size_t& at, const field_t& prev, field_t& f) {
        f.type = prev.type;
        if (prev.type == F_FLOAT || prev.type == F_INT) {
            uint64_t v;
            if (!read_varint(s, at, v))
                return false;
            f.bits = prev.type == F_FLOAT ? (prev.bits ^ v) & 0xffffffffu : (uint64_t)((int64_t)prev.bits + unzig(v));
            return true;
        }
        return get_plain(s, at, prev.type, f);
    }

    bool decode_v2(const std::string& s, const std::map<int, std::vector<uint8_t>>& schema, std::vector<item_t>& out) {
        size_t at = 0;
        int last = 0;
        std::unordered_map<int, state_t> st;
        while (at < s.size()) {
            uint64_t id, dt, ref;
            if (!read_varint(s, at, id) || !read_varint(s, at, dt) || !read_varint(s, at, ref))
                return false;
            item_t it{(int)id, last + (int)unzig(dt), 0, {}};
            last = it.tick;
            state_t& ss = st[it.id];
            if (ref) {
                if (ref - 1 >= ss.table.size())
                    return false;
                it.f = ss.table[ref - 1];
            } else {
                auto sc = schema.find(it.id);
                if (sc == schema.end())
                    return false;
                const std::vector<uint8_t>& types = sc->second;
                it.f.resize(types.size());
                if (!types.empty() && !get_plain(s, at, types[0], it.f[0]))
                    return false;
                uint64_t actor = it.f.empty() ? 0 : it.f[0].bits;
                auto prev = ss.last.find(actor);
                bool have = prev != ss.last.end() && prev->second.size() == it.f.size();
                uint64_t mask;
                if (!read_varint(s, at, mask))
                    return false;
                for (size_t k = 1; k < it.f.size(); k++) {
                    bool changed = mask & (1ull << (k - 1));
                    if (!changed) {
                        if (!have)
                            return false;
                        it.f[k] = prev->second[k];
                    } else if (have) {
                        if (!get_change(s, at, prev->second[k], it.f[k]))
                            return false;
                    } else if (!get_plain(s, at, types[k], it.f[k])) {
                        return false;
                    }
                }
                ss.seen.emplace(key_of(it.f), (uint32_t)ss.table.size());
                ss.table.push_back(it.f);
            }
            if (!it.f.empty())
                ss.last[it.f[0].bits] = it.f;
            out.push_back(std::move(it));
        }
        return true;
    }
}

int events_bench(int argc, char** argv) {
    if (argc < 3) {
        printf("usage: bench events <demo> [dump prefix]\n");
        return 2;
    }
    auto t0 = std::chrono::steady_clock::now();
    parser_t* p = new parser_t();
    if (!parser::open(*p, argv[2])) {
        printf("open failed: %s\n", p->err.c_str());
        return 1;
    }
    log_t l;
    callbacks_t cb;
    cb.user = &l;
    cb.on_event = on_event;
    cb.on_bullet = on_bullet;
    bool ran = parser::run(*p, cb);
    int ticks = p->tick;
    demo::close(p->demo);
    delete p;
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    uint64_t strings = 0;
    for (const std::string& s : l.strings)
        strings += s.size() + 1;
    std::map<int, std::vector<uint8_t>> schema;
    for (const item_t& it : l.items) {
        std::vector<uint8_t> types;
        for (const field_t& f : it.f)
            types.push_back(f.type);
        schema.emplace(it.id, types);
    }
    std::map<int, uint64_t> p1, p2;
    auto a = std::chrono::steady_clock::now();
    std::string v1 = encode_v1(l.items, &p1);
    double t1 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    a = std::chrono::steady_clock::now();
    std::string v2 = encode_v2(l.items, &p2);
    double t2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    a = std::chrono::steady_clock::now();
    std::vector<item_t> back;
    bool ok = decode_v2(v2, schema, back);
    double t3 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    bool same = ok && back == l.items && encode_v1(back, nullptr) == v1;

    printf("%s: %s, %d ticks, %zu items, parsed in %.1f s\n", argv[2], ran ? "ok" : "stopped early", ticks, l.items.size(), secs);
    printf("v1: %7.1f KB  (encode %.1f ms)\n", (v1.size() + strings) / 1024.0, t1);
    printf("v2: %7.1f KB  (encode %.1f ms, decode %.1f ms)  %.2fx smaller, round trip %s\n", (v2.size() + strings) / 1024.0, t2, t3,
           (double)(v1.size() + strings) / (v2.size() + strings), same ? "BIT FOR BIT EQUAL" : "DIFFERENT");
    std::vector<std::pair<uint64_t, int>> order;
    for (const auto& [id, b] : p1)
        order.push_back({b, id});
    std::sort(order.rbegin(), order.rend());
    for (size_t i = 0; i < order.size() && i < 10; i++) {
        int id = order[i].second;
        printf("  %-28s v1 %7.1f KB  v2 %7.1f KB\n", l.names[id].c_str(), p1[id] / 1024.0, p2[id] / 1024.0);
    }
    auto size_of = [&](auto keep) {
        std::vector<item_t> sub;
        for (const item_t& it : l.items)
            if (keep(it))
                sub.push_back(it);
        std::vector<item_t> again;
        std::string enc = encode_v2(sub, nullptr);
        bool eq = decode_v2(enc, schema, again) && again == sub;
        printf("  %-40s %6zu items  v2 %6.1f KB  %s\n", "", sub.size(), (enc.size() + strings) / 1024.0, eq ? "round trip ok" : "ROUND TRIP FAILED");
        return enc.size();
    };
    printf("known event kinds only:\n");
    size_of([](const item_t& it) { return it.kind > 0; });
    printf("basic (no shots, footsteps, reloads, weapon_fire):\n");
    size_of([](const item_t& it) { return it.kind > 0 && it.kind != ek_weapon_fire && it.kind != ek_player_footstep && it.kind != ek_weapon_reload; });
    if (argc > 3) {
        for (auto [suffix, data] : {std::pair<const char*, std::string*>{".v1", &v1}, {".v2", &v2}}) {
            FILE* f = fopen((std::string(argv[3]) + suffix).c_str(), "wb");
            fwrite(data->data(), 1, data->size(), f);
            fclose(f);
        }
    }
    return same ? 0 : 1;
}
