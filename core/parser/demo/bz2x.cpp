// bz2x - a bzip2 decoder written from scratch for cs2voice (MIT, see zstdx.h)

#include "pch.h"

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

#include "parser/demo/bz2x.h"

namespace bz2x {
    const int MAX_GROUPS = 6;
    const int MAX_ALPHA = 258;
    const int MAX_CODE_LEN = 20;
    const int MAX_SELECTORS = 18002;
    const int GROUP_SIZE = 50;
    const uint64_t BLOCK_MAGIC = 0x314159265359ull;
    const uint64_t END_MAGIC = 0x177245385090ull;

    struct crc_table_t {
        uint32_t t[256];
        crc_table_t() {
            for (uint32_t i = 0; i < 256; i++) {
                uint32_t c = i << 24;
                for (int k = 0; k < 8; k++)
                    c = c & 0x80000000u ? (c << 1) ^ 0x04c11db7u : c << 1;
                t[i] = c;
            }
        }
    };
    const crc_table_t CRC;

    struct bits_t {
        const uint8_t* p;
        const uint8_t* end;
        uint64_t buf = 0;
        int have = 0;
        int pad = 0;

        void fill() {
            while (have <= 56) {
                uint64_t b = 0;
                if (p < end)
                    b = *p++;
                else
                    pad += 8;
                buf |= b << (56 - have);
                have += 8;
            }
        }
        bool past() const {
            return have < pad;
        }
        uint32_t get(int n) {
            if (have < n)
                fill();
            uint32_t v = (uint32_t)(buf >> (64 - n));
            buf <<= n;
            have -= n;
            return v;
        }
        uint32_t bit() {
            return get(1);
        }
        void align() {
            int drop = have & 7;
            buf <<= drop;
            have -= drop;
        }
        const uint8_t* at() const {
            return p - (have - pad) / 8;
        }
    };

    struct table_t {
        int min_len = 0;
        int max_len = 0;
        int32_t limit[MAX_CODE_LEN + 2];
        int32_t base[MAX_CODE_LEN + 2];
        uint16_t perm[MAX_ALPHA];
    };

    struct block_t {
        size_t index = 0;
        uint32_t crc = 0;
        uint32_t orig = 0;
        uint32_t n = 0;
        std::vector<uint32_t> tt;
        uint32_t counts[256];
        std::string out;
        std::string err;
        bool done = false;
    };

    bool build(table_t& t, const uint8_t* len, int alpha, std::string& err) {
        t.min_len = 32;
        t.max_len = 0;
        for (int i = 0; i < alpha; i++) {
            t.min_len = std::min<int>(t.min_len, len[i]);
            t.max_len = std::max<int>(t.max_len, len[i]);
        }
        int pp = 0;
        for (int l = t.min_len; l <= t.max_len; l++)
            for (int s = 0; s < alpha; s++)
                if (len[s] == l)
                    t.perm[pp++] = (uint16_t)s;
        int32_t count[MAX_CODE_LEN + 2] = {};
        for (int i = 0; i < alpha; i++)
            count[len[i] + 1]++;
        for (int i = 1; i < MAX_CODE_LEN + 2; i++)
            count[i] += count[i - 1];
        int32_t vec = 0;
        for (int i = 0; i < MAX_CODE_LEN + 2; i++)
            t.limit[i] = -1;
        for (int i = t.min_len; i <= t.max_len; i++) {
            vec += count[i + 1] - count[i];
            t.limit[i] = vec - 1;
            vec <<= 1;
        }
        for (int i = 0; i < MAX_CODE_LEN + 2; i++)
            t.base[i] = count[i];
        for (int i = t.min_len + 1; i <= t.max_len; i++)
            t.base[i] = ((t.limit[i - 1] + 1) << 1) - count[i];
        if (vec > (1 << (t.max_len + 1))) {
            err = "bad huffman lengths";
            return false;
        }
        return true;
    }

    bool read_block(bits_t& in, block_t& b, uint32_t block_max, std::string& err) {
        b.crc = in.get(32);
        if (in.bit()) {
            err = "randomised blocks are not supported";
            return false;
        }
        b.orig = in.get(24);

        uint8_t unseq[256];
        int in_use = 0;
        uint32_t groups16 = in.get(16);
        for (int i = 0; i < 16; i++) {
            if (!(groups16 & (0x8000u >> i)))
                continue;
            uint32_t bits = in.get(16);
            for (int j = 0; j < 16; j++)
                if (bits & (0x8000u >> j))
                    unseq[in_use++] = (uint8_t)(i * 16 + j);
        }
        if (in_use == 0) {
            err = "block uses no symbols";
            return false;
        }
        const int alpha = in_use + 2;

        const int n_groups = (int)in.get(3);
        if (n_groups < 2 || n_groups > MAX_GROUPS) {
            err = "bad group count";
            return false;
        }
        int n_sel = (int)in.get(15);
        if (n_sel < 1) {
            err = "no selectors";
            return false;
        }
        std::vector<uint8_t> sel((size_t)std::min(n_sel, MAX_SELECTORS));
        uint8_t pos[MAX_GROUPS];
        for (int i = 0; i < n_groups; i++)
            pos[i] = (uint8_t)i;
        for (int i = 0; i < n_sel; i++) {
            int j = 0;
            while (in.bit()) {
                if (++j >= n_groups) {
                    err = "bad selector";
                    return false;
                }
            }
            if (i < MAX_SELECTORS) {
                uint8_t v = pos[j];
                for (; j > 0; j--)
                    pos[j] = pos[j - 1];
                pos[0] = v;
                sel[i] = v;
            }
        }
        n_sel = (int)sel.size();

        table_t tables[MAX_GROUPS];
        for (int g = 0; g < n_groups; g++) {
            uint8_t len[MAX_ALPHA];
            int cur = (int)in.get(5);
            for (int s = 0; s < alpha; s++) {
                for (;;) {
                    if (cur < 1 || cur > MAX_CODE_LEN) {
                        err = "bad code length";
                        return false;
                    }
                    if (!in.bit())
                        break;
                    cur += in.bit() ? -1 : 1;
                }
                len[s] = (uint8_t)cur;
            }
            if (!build(tables[g], len, alpha, err))
                return false;
        }

        uint8_t mtf[256];
        for (int i = 0; i < 256; i++)
            mtf[i] = (uint8_t)i;
        memset(b.counts, 0, sizeof(b.counts));
        b.tt.resize(block_max);
        uint32_t* tt = b.tt.data();
        uint32_t n = 0;
        const int eob = in_use + 1;
        int group = -1;
        int left = 0;
        const table_t* t = nullptr;

        auto next = [&](int& sym) -> bool {
            if (left == 0) {
                if (++group >= n_sel) {
                    err = "ran out of selectors";
                    return false;
                }
                left = GROUP_SIZE;
                t = &tables[sel[group]];
            }
            left--;
            int l = t->min_len;
            int32_t code = (int32_t)in.get(l);
            while (code > t->limit[l]) {
                if (++l > t->max_len) {
                    err = "bad huffman code";
                    return false;
                }
                code = (code << 1) | (int32_t)in.bit();
            }
            int idx = code - t->base[l];
            if (idx < 0 || idx >= alpha) {
                err = "bad huffman code";
                return false;
            }
            sym = t->perm[idx];
            return true;
        };

        int sym = 0;
        if (!next(sym))
            return false;
        for (;;) {
            if (in.past()) {
                err = "truncated";
                return false;
            }
            if (sym == eob)
                break;
            if (sym <= 1) {
                uint32_t run = 0;
                uint32_t weight = 1;
                do {
                    if (weight > block_max) {
                        err = "run too long";
                        return false;
                    }
                    run += sym == 0 ? weight : weight << 1;
                    weight <<= 1;
                    if (!next(sym))
                        return false;
                } while (sym <= 1);
                if (run > block_max - n) {
                    err = "block overflow";
                    return false;
                }
                uint8_t c = unseq[mtf[0]];
                b.counts[c] += run;
                for (uint32_t k = 0; k < run; k++)
                    tt[n++] = c;
                continue;
            }
            if (n >= block_max) {
                err = "block overflow";
                return false;
            }
            int k = sym - 1;
            uint8_t v = mtf[k];
            memmove(mtf + 1, mtf, (size_t)k);
            mtf[0] = v;
            uint8_t c = unseq[v];
            b.counts[c]++;
            tt[n++] = c;
            if (!next(sym))
                return false;
        }
        if (b.orig >= n) {
            err = "bad origin pointer";
            return false;
        }
        b.n = n;
        return true;
    }

    void finish_block(block_t& b) {
        uint32_t* tt = b.tt.data();
        uint32_t cf[256];
        uint32_t sum = 0;
        for (int i = 0; i < 256; i++) {
            cf[i] = sum;
            sum += b.counts[i];
        }
        for (uint32_t i = 0; i < b.n; i++) {
            uint32_t c = tt[i] & 0xff;
            tt[cf[c]++] |= i << 8;
        }
        std::string& out = b.out;
        out.resize((size_t)b.n + b.n / 4 + 1024);
        char* o = out.data();
        size_t at = 0;
        uint32_t pos = tt[b.orig] >> 8;
        int run = 0;
        int last = -1;
        uint32_t crc = 0xffffffffu;
        for (uint32_t i = 0; i < b.n; i++) {
            pos = tt[pos];
            int c = (int)(pos & 0xff);
            pos >>= 8;
            if (run == 4) {
                if (at + (size_t)c > out.size()) {
                    out.resize(out.size() * 2 + (size_t)c);
                    o = out.data();
                }
                for (int k = 0; k < c; k++) {
                    o[at++] = (char)last;
                    crc = (crc << 8) ^ CRC.t[(crc >> 24) ^ (uint32_t)last];
                }
                run = 0;
                continue;
            }
            if (c == last)
                run++;
            else {
                run = 1;
                last = c;
            }
            if (at >= out.size()) {
                out.resize(out.size() * 2);
                o = out.data();
            }
            o[at++] = (char)c;
            crc = (crc << 8) ^ CRC.t[(crc >> 24) ^ (uint32_t)c];
        }
        out.resize(at);
        b.tt.clear();
        b.tt.shrink_to_fit();
        if (~crc != b.crc)
            b.err = "block crc mismatch";
    }

    bool is_bz2(const uint8_t* p, size_t n) {
        return n >= 4 && p[0] == 'B' && p[1] == 'Z' && p[2] == 'h' && p[3] >= '1' && p[3] <= '9';
    }

    bool decompress(const uint8_t* src, size_t n, const sink_t& sink, std::string& err, int threads) {
        if (!is_bz2(src, n)) {
            err = "not a bzip2 stream";
            return false;
        }
        if (threads <= 0)
            threads = (int)std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);

        std::mutex mu;
        std::condition_variable wake;
        std::condition_variable done_cv;
        std::deque<std::shared_ptr<block_t>> work;
        std::deque<std::shared_ptr<block_t>> order;
        bool closing = false;

        std::vector<std::thread> pool;
        for (int i = 0; i < threads; i++)
            pool.emplace_back([&] {
                for (;;) {
                    std::shared_ptr<block_t> b;
                    {
                        std::unique_lock<std::mutex> lock(mu);
                        wake.wait(lock, [&] { return closing || !work.empty(); });
                        if (work.empty())
                            return;
                        b = work.front();
                        work.pop_front();
                    }
                    finish_block(*b);
                    {
                        std::lock_guard<std::mutex> lock(mu);
                        b->done = true;
                    }
                    done_cv.notify_all();
                }
            });

        bool ok = true;
        auto drain = [&](size_t keep) {
            for (;;) {
                std::shared_ptr<block_t> head;
                {
                    std::unique_lock<std::mutex> lock(mu);
                    if (order.size() <= keep && (order.empty() || !order.front()->done))
                        return;
                    done_cv.wait(lock, [&] { return order.front()->done; });
                    head = order.front();
                    order.pop_front();
                }
                if (!ok)
                    continue;
                if (!head->err.empty()) {
                    err = head->err + " in block " + std::to_string(head->index);
                    ok = false;
                    continue;
                }
                if (!sink(head->out.data(), head->out.size())) {
                    err = "stopped";
                    ok = false;
                }
            }
        };

        bits_t in{src, src + n};
        size_t index = 0;
        uint32_t stream_crc_mix = 0;
        const size_t in_flight = (size_t)threads * 2;
        while (ok) {
            if (in.get(8) != 'B' || in.get(8) != 'Z' || in.get(8) != 'h') {
                err = "bad stream header";
                ok = false;
                break;
            }
            uint32_t level = in.get(8);
            if (level < '1' || level > '9') {
                err = "bad block size";
                ok = false;
                break;
            }
            const uint32_t block_max = (level - '0') * 100000;
            stream_crc_mix = 0;
            bool end = false;
            while (ok && !end) {
                uint64_t magic = (uint64_t)in.get(24) << 24;
                magic |= in.get(24);
                if (magic == BLOCK_MAGIC) {
                    auto b = std::make_shared<block_t>();
                    b->index = index++;
                    if (!read_block(in, *b, block_max, err)) {
                        err += " in block " + std::to_string(b->index);
                        ok = false;
                        break;
                    }
                    stream_crc_mix = ((stream_crc_mix << 1) | (stream_crc_mix >> 31)) ^ b->crc;
                    {
                        std::lock_guard<std::mutex> lock(mu);
                        work.push_back(b);
                        order.push_back(b);
                    }
                    wake.notify_one();
                    drain(in_flight);
                } else if (magic == END_MAGIC) {
                    uint32_t want = in.get(32);
                    if (want != stream_crc_mix) {
                        err = "stream crc mismatch";
                        ok = false;
                    }
                    in.align();
                    end = true;
                } else {
                    err = "bad block magic";
                    ok = false;
                }
                if (in.past()) {
                    err = "truncated";
                    ok = false;
                }
            }
            const uint8_t* next = in.at();
            if (!ok || !is_bz2(next, (size_t)(in.end - next)))
                break;
        }
        drain(0);
        {
            std::lock_guard<std::mutex> lock(mu);
            closing = true;
        }
        wake.notify_all();
        for (std::thread& t : pool)
            t.join();
        return ok;
    }
}
