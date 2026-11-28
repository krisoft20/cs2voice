#include "pch.h"

#include <atomic>
#include <thread>

#include "analysis/perfs.h"
#include "bridge/jobs.h"
#include "dbg.h"
#include "json/json.h"
#include "media/clips.h"
#include "platform/crypt.h"
#include "platform/window.h"
#include "records/backup.h"
#include "store/store.h"
#include "text.h"

// .cs2vbak, format 1
//
// Header, never encrypted:
//   "CS2VBAK\0"  u16 format = 1  u16 flags (1 = encrypted)  u32 chunk size
//   encrypted only: u32 PBKDF2 iterations  salt[16]  nonce prefix[8]  u16 hint length  hint (UTF-8)
//   u32 CRC-32C of everything above
//
// Body: chunks of at most the chunk size.
//   u32 length, top bit set on the last chunk   data   then
//   encrypted: 16 byte AES-256-GCM tag; nonce = prefix + u32 chunk index; extra data = header + length
//   plain:     u32 CRC-32C of chunk index + length + data
// A missing, reordered or cut chunk fails the same check as a changed byte.
//
// The chunks carry one stream of entries:
//   u8 type  u16 name length  name  u64 size  data  u32 CRC-32C of the data
//   type 0 = manifest (JSON), 1 = file, 2 = end
// File names start with data/, clips/, clipmeta/ or replays/.

namespace backup {
    const char MAGIC[8] = {'C', 'S', '2', 'V', 'B', 'A', 'K', 0};
    const uint16_t FORMAT = 1;
    const uint16_t F_ENCRYPTED = 1;
    const uint32_t CHUNK = 1u << 20;
    const uint32_t LAST = 0x80000000u;
    const wchar_t* STAGE = L"\\import";
    const wchar_t* READY = L"\\import\\ready";

    const char* TEXT_PARTS[] = {"matches.txt", "history.txt", "profiles.txt", "faceit.txt", "settings.txt", "opened.txt", "downloads.txt"};
    const char* STORE_PARTS[] = {"rosters.db", "perfs.db"};

    std::wstring g_data;
    std::thread g_worker;
    std::atomic<bool> g_cancel = false;
    std::atomic<bool> g_busy = false;

    void post(const std::string& state, const std::string& rest = "") {
        window::post_json("{\"type\":\"backup\",\"state\":\"" + state + "\"" + rest + "}");
    }

    std::string q(const std::string& s) {
        return "\"" + json::escape(s) + "\"";
    }

    struct file_t {
        std::string name;
        std::wstring path;
        uint64_t size = 0;
    };

    uint64_t size_of(const std::wstring& path) {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            return UINT64_MAX;
        return ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    }

    void list_dir(const std::wstring& dir, const std::string& prefix, bool deep, std::vector<file_t>& out) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
            return;
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..")
                continue;
            std::string name = prefix + text::utf8(n);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (deep)
                    list_dir(dir + L"\\" + n, name + "/", true, out);
            } else if (n.size() < 5 || n.compare(n.size() - 5, 5, L".part") != 0) {
                out.push_back({name, dir + L"\\" + n, ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow});
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    int count_dirs(const std::wstring& dir) {
        int n = 0;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        do
            n += (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0;
        while (FindNextFileW(h, &fd));
        FindClose(h);
        return n;
    }

    int count_lines(const std::wstring& path) {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f)
            return 0;
        int n = 0, c;
        while ((c = fgetc(f)) != EOF)
            n += c == '\n';
        fclose(f);
        return n > 0 ? n - 1 : 0;
    }

    std::string sizes_json() {
        std::vector<file_t> c, m, r;
        list_dir(clips::dir(), "", false, c);
        list_dir(g_data + L"\\clips", "", false, m);
        list_dir(g_data + L"\\replays", "", true, r);
        uint64_t cb = 0, rb = 0;
        for (const file_t& f : c)
            cb += f.size;
        for (const file_t& f : m)
            cb += f.size;
        for (const file_t& f : r)
            rb += f.size;
        uint64_t results = 0;
        for (const char* name : TEXT_PARTS)
            if (uint64_t n = size_of(g_data + L"\\" + text::wide(name)); n != UINT64_MAX)
                results += n;
        for (const char* name : STORE_PARTS)
            if (uint64_t n = size_of(g_data + L"\\" + text::wide(name)); n != UINT64_MAX)
                results += n;
        return "{\"results\":{\"matches\":" + std::to_string(count_lines(g_data + L"\\history.txt")) + ",\"bytes\":" + std::to_string(results) +
               "},\"clips\":{\"files\":" + std::to_string(c.size()) + ",\"bytes\":" + std::to_string(cb) + "},\"replays\":{\"matches\":" +
               std::to_string(count_dirs(g_data + L"\\replays")) + ",\"bytes\":" + std::to_string(rb) + "}}";
    }

    struct header_t {
        bool encrypted = false;
        uint32_t chunk = CHUNK;
        uint32_t iterations = 0;
        uint8_t salt[16] = {};
        uint8_t prefix[8] = {};
        std::string hint;
        std::string bytes;
    };

    void put_u16(std::string& s, uint16_t v) {
        s.append((const char*)&v, 2);
    }
    void put_u32(std::string& s, uint32_t v) {
        s.append((const char*)&v, 4);
    }
    void put_u64(std::string& s, uint64_t v) {
        s.append((const char*)&v, 8);
    }

    std::string head_bytes(const header_t& h) {
        std::string s(MAGIC, 8);
        put_u16(s, FORMAT);
        put_u16(s, h.encrypted ? F_ENCRYPTED : 0);
        put_u32(s, h.chunk);
        if (h.encrypted) {
            put_u32(s, h.iterations);
            s.append((const char*)h.salt, 16);
            s.append((const char*)h.prefix, 8);
            put_u16(s, (uint16_t)h.hint.size());
            s += h.hint;
        }
        put_u32(s, store::crc32c(0, s.data(), s.size()));
        return s;
    }

    bool read_head(FILE* f, header_t& h, std::string& err) {
        auto take = [&](void* dst, size_t n) {
            if (fread(dst, 1, n, f) != n)
                return false;
            h.bytes.append((const char*)dst, n);
            return true;
        };
        char magic[8];
        uint16_t format = 0, flags = 0;
        if (!take(magic, 8) || memcmp(magic, MAGIC, 8) != 0) {
            err = "not a backup";
            return false;
        }
        if (!take(&format, 2) || !take(&flags, 2) || !take(&h.chunk, 4)) {
            err = "damaged";
            return false;
        }
        if (format != FORMAT) {
            err = "made by a newer cs2voice";
            return false;
        }
        h.encrypted = flags & F_ENCRYPTED;
        if (h.encrypted) {
            uint16_t hint_len = 0;
            if (!take(&h.iterations, 4) || !take(h.salt, 16) || !take(h.prefix, 8) || !take(&hint_len, 2)) {
                err = "damaged";
                return false;
            }
            h.hint.resize(hint_len);
            if (hint_len && !take(h.hint.data(), hint_len)) {
                err = "damaged";
                return false;
            }
        }
        uint32_t crc = 0;
        if (fread(&crc, 4, 1, f) != 1 || crc != store::crc32c(0, h.bytes.data(), h.bytes.size()) || h.chunk == 0 || h.chunk > (64u << 20) ||
            (h.encrypted && (h.iterations < 10000 || h.iterations > 100000000))) {
            err = "damaged";
            return false;
        }
        put_u32(h.bytes, crc);
        return true;
    }

    void nonce_of(const header_t& h, uint32_t index, uint8_t nonce[12]) {
        memcpy(nonce, h.prefix, 8);
        memcpy(nonce + 8, &index, 4);
    }

    struct sink_t {
        FILE* f = nullptr;
        header_t h;
        crypt::gcm_t* g = nullptr;
        uint32_t index = 0;
        std::string buf;
        bool ok = true;

        void emit(size_t n, bool last) {
            uint32_t len = (uint32_t)n | (last ? LAST : 0);
            std::string data = buf.substr(0, n);
            buf.erase(0, n);
            ok = ok && fwrite(&len, 4, 1, f) == 1;
            if (g) {
                std::string aad = h.bytes;
                put_u32(aad, len);
                uint8_t nonce[12], tag[16];
                nonce_of(h, index, nonce);
                ok = ok && crypt::seal(g, nonce, aad.data(), aad.size(), (uint8_t*)data.data(), data.size(), tag);
                ok = ok && fwrite(data.data(), 1, data.size(), f) == data.size() && fwrite(tag, 1, 16, f) == 16;
            } else {
                uint32_t crc = store::crc32c(0, &index, 4);
                crc = store::crc32c(crc, &len, 4);
                crc = store::crc32c(crc, data.data(), data.size());
                ok = ok && fwrite(data.data(), 1, data.size(), f) == data.size() && fwrite(&crc, 4, 1, f) == 1;
            }
            index++;
        }

        void put(const void* p, size_t n) {
            buf.append((const char*)p, n);
            while (buf.size() >= h.chunk)
                emit(h.chunk, false);
        }

        void finish() {
            while (buf.size() > h.chunk)
                emit(h.chunk, false);
            emit(buf.size(), true);
        }
    };

    struct source_t {
        FILE* f = nullptr;
        header_t h;
        crypt::gcm_t* g = nullptr;
        uint32_t index = 0;
        std::string buf;
        size_t pos = 0;
        bool last = false;
        std::string err;

        bool fill() {
            if (last) {
                err = "damaged";
                return false;
            }
            uint32_t len = 0;
            if (fread(&len, 4, 1, f) != 1) {
                err = "damaged";
                return false;
            }
            uint32_t n = len & ~LAST;
            if (n > h.chunk) {
                err = "damaged";
                return false;
            }
            buf.resize(n);
            pos = 0;
            if (n && fread(buf.data(), 1, n, f) != n) {
                err = "damaged";
                return false;
            }
            if (g) {
                uint8_t tag[16], nonce[12];
                if (fread(tag, 1, 16, f) != 16) {
                    err = "damaged";
                    return false;
                }
                std::string aad = h.bytes;
                put_u32(aad, len);
                nonce_of(h, index, nonce);
                if (!crypt::unseal(g, nonce, aad.data(), aad.size(), (uint8_t*)buf.data(), buf.size(), tag)) {
                    err = index == 0 ? "wrong password" : "damaged";
                    return false;
                }
            } else {
                uint32_t crc = 0;
                if (fread(&crc, 4, 1, f) != 1) {
                    err = "damaged";
                    return false;
                }
                uint32_t want = store::crc32c(0, &index, 4);
                want = store::crc32c(want, &len, 4);
                want = store::crc32c(want, buf.data(), buf.size());
                if (crc != want) {
                    err = "damaged";
                    return false;
                }
            }
            last = (len & LAST) != 0;
            index++;
            return true;
        }

        bool get(void* dst, size_t n) {
            uint8_t* d = (uint8_t*)dst;
            while (n) {
                if (pos == buf.size() && !fill())
                    return false;
                size_t k = std::min(n, buf.size() - pos);
                memcpy(d, buf.data() + pos, k);
                pos += k;
                d += k;
                n -= k;
            }
            return true;
        }

        bool done() {
            if (pos != buf.size() || !last || fgetc(f) != EOF) {
                err = "damaged";
                return false;
            }
            return true;
        }
    };

    struct progress_t {
        const char* what;
        uint64_t total = 0;
        uint64_t done = 0;
        ULONGLONG shown = 0;
        void add(uint64_t n) {
            done += n;
            ULONGLONG now = GetTickCount64();
            if (now - shown >= 200) {
                shown = now;
                post("progress", std::string(",\"what\":\"") + what + "\",\"done\":" + std::to_string(done) + ",\"total\":" + std::to_string(total));
            }
        }
    };

    void put_entry_head(sink_t& s, uint8_t type, const std::string& name, uint64_t size) {
        s.put(&type, 1);
        uint16_t n = (uint16_t)name.size();
        s.put(&n, 2);
        s.put(name.data(), name.size());
        s.put(&size, 8);
    }

    bool put_file(sink_t& s, const file_t& f, progress_t& p, std::string& err) {
        FILE* in = _wfopen(f.path.c_str(), L"rb");
        if (!in) {
            err = "cant read " + f.name;
            return false;
        }
        put_entry_head(s, 1, f.name, f.size);
        std::vector<char> buf(1 << 20);
        uint64_t left = f.size;
        uint32_t crc = 0;
        while (left && s.ok && !g_cancel) {
            size_t n = fread(buf.data(), 1, (size_t)std::min<uint64_t>(left, buf.size()), in);
            if (!n)
                break;
            crc = store::crc32c(crc, buf.data(), n);
            s.put(buf.data(), n);
            left -= n;
            p.add(n);
        }
        fclose(in);
        if (left) {
            err = g_cancel ? "cancelled" : "cant read " + f.name;
            return false;
        }
        s.put(&crc, 4);
        return s.ok;
    }

    bool run_export(const std::wstring& to, bool with_clips, bool with_replays, const std::string& password, const std::string& hint, std::string& err) {
        std::wstring tmp = g_data + L"\\backup-tmp";
        CreateDirectoryW(tmp.c_str(), nullptr);
        std::vector<file_t> files;
        bool ok = true;
        for (const char* name : STORE_PARTS) {
            std::wstring at = tmp + L"\\" + text::wide(name);
            bool snap = std::string(name) == "rosters.db" ? jobs::snapshot(at, err) : perfs::snapshot(at, err);
            if (snap)
                files.push_back({std::string("data/") + name, at, size_of(at)});
            ok = ok && snap;
        }
        for (const char* name : TEXT_PARTS) {
            std::wstring at = g_data + L"\\" + text::wide(name);
            if (size_of(at) != UINT64_MAX)
                files.push_back({std::string("data/") + name, at, size_of(at)});
        }
        int clip_files = 0, replay_dirs = 0;
        uint64_t clip_bytes = 0, replay_bytes = 0;
        if (with_clips) {
            size_t before = files.size();
            list_dir(clips::dir(), "clips/", false, files);
            list_dir(g_data + L"\\clips", "clipmeta/", false, files);
            for (size_t i = before; i < files.size(); i++) {
                clip_bytes += files[i].size;
                clip_files += files[i].name.compare(0, 6, "clips/") == 0;
            }
        }
        if (with_replays) {
            size_t before = files.size();
            list_dir(g_data + L"\\replays", "replays/", true, files);
            for (size_t i = before; i < files.size(); i++)
                replay_bytes += files[i].size;
            replay_dirs = count_dirs(g_data + L"\\replays");
        }
        progress_t p{"export"};
        for (const file_t& f : files)
            p.total += f.size;

        sink_t s;
        s.h.encrypted = !password.empty();
        if (s.h.encrypted) {
            s.h.iterations = crypt::KDF_ITERATIONS;
            s.h.hint = hint.substr(0, 200);
            uint8_t key[32];
            ok = ok && crypt::random(s.h.salt, 16) && crypt::random(s.h.prefix, 8) && crypt::derive(password, s.h.salt, s.h.iterations, key);
            s.g = ok ? crypt::open(key) : nullptr;
            SecureZeroMemory(key, sizeof(key));
            if (!s.g && ok) {
                ok = false;
                err = "encryption is not available";
            }
        }
        s.h.bytes = head_bytes(s.h);
        std::wstring part = to + L".part";
        s.f = ok ? _wfopen(part.c_str(), L"wb") : nullptr;
        if (ok && !s.f) {
            ok = false;
            err = "cant write the backup file";
        }
        if (ok) {
            fwrite(s.h.bytes.data(), 1, s.h.bytes.size(), s.f);
            std::string manifest = "{\"app\":\"" CS2VOICE_VERSION "\",\"created\":" + std::to_string((long long)time(nullptr)) +
                                   ",\"matches\":" + std::to_string(count_lines(g_data + L"\\history.txt")) + ",\"clips\":" + std::to_string(clip_files) +
                                   ",\"clip_bytes\":" + std::to_string(clip_bytes) + ",\"replays\":" + std::to_string(replay_dirs) +
                                   ",\"replay_bytes\":" + std::to_string(replay_bytes) + ",\"bytes\":" + std::to_string(p.total) + "}";
            put_entry_head(s, 0, "", manifest.size());
            s.put(manifest.data(), manifest.size());
            uint32_t crc = store::crc32c(0, manifest.data(), manifest.size());
            s.put(&crc, 4);
            for (const file_t& f : files)
                if (!(ok = put_file(s, f, p, err)))
                    break;
            if (ok) {
                put_entry_head(s, 2, "", 0);
                uint32_t zero = store::crc32c(0, nullptr, 0);
                s.put(&zero, 4);
                s.finish();
            }
            ok = ok && s.ok && fflush(s.f) == 0;
            ok = fclose(s.f) == 0 && ok;
        }
        crypt::close(s.g);
        for (const char* name : STORE_PARTS)
            DeleteFileW((tmp + L"\\" + text::wide(name)).c_str());
        RemoveDirectoryW(tmp.c_str());
        if (ok && !MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            ok = false;
            err = "cant write the backup file";
        }
        if (!ok) {
            DeleteFileW(part.c_str());
            if (err.empty())
                err = "cant write the backup file";
        }
        dbg::print("[backup] export %s: %zu files, %llu bytes%s%s", ok ? "done" : "failed", files.size(), (unsigned long long)p.total,
                   s.h.encrypted ? ", encrypted" : "", ok ? "" : (", " + err).c_str());
        return ok;
    }

    bool peek(const std::wstring& path, peek_t& out, std::string& err) {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) {
            err = "cant read the file";
            return false;
        }
        header_t h;
        bool ok = read_head(f, h, err);
        fclose(f);
        out.encrypted = h.encrypted;
        out.hint = h.hint;
        return ok;
    }

    bool open_source(const std::wstring& path, const std::string& password, source_t& s, std::string& manifest, std::string& err) {
        s.f = _wfopen(path.c_str(), L"rb");
        if (!s.f) {
            err = "cant read the file";
            return false;
        }
        if (!read_head(s.f, s.h, err))
            return false;
        if (s.h.encrypted) {
            if (password.empty()) {
                err = "wrong password";
                return false;
            }
            uint8_t key[32];
            bool ok = crypt::derive(password, s.h.salt, s.h.iterations, key);
            s.g = ok ? crypt::open(key) : nullptr;
            SecureZeroMemory(key, sizeof(key));
            if (!s.g) {
                err = "encryption is not available";
                return false;
            }
        }
        uint8_t type = 0;
        uint16_t n = 0;
        uint64_t size = 0;
        uint32_t crc = 0;
        if (!s.get(&type, 1) || !s.get(&n, 2) || type != 0 || n != 0 || !s.get(&size, 8) || size > (1u << 20)) {
            err = s.err.empty() ? "damaged" : s.err;
            return false;
        }
        manifest.resize((size_t)size);
        if (!s.get(manifest.data(), manifest.size()) || !s.get(&crc, 4) || crc != store::crc32c(0, manifest.data(), manifest.size())) {
            err = s.err.empty() ? "damaged" : s.err;
            return false;
        }
        return true;
    }

    void close_source(source_t& s) {
        if (s.f)
            fclose(s.f);
        crypt::close(s.g);
        s.f = nullptr;
        s.g = nullptr;
    }

    bool place(const std::string& name, std::wstring& to, std::string& group) {
        size_t slash = name.find('/');
        if (slash == std::string::npos || name.find("..") != std::string::npos || name.find(':') != std::string::npos || name.find('\\') != std::string::npos ||
            name.size() > 400)
            return false;
        group = name.substr(0, slash);
        std::string rest = name.substr(slash + 1);
        if (rest.empty() || rest[0] == '/')
            return false;
        std::wstring sub = text::wide(rest);
        std::replace(sub.begin(), sub.end(), L'/', L'\\');
        if (group == "data") {
            bool known = false;
            for (const char* p : TEXT_PARTS)
                known |= rest == p;
            for (const char* p : STORE_PARTS)
                known |= rest == p;
            if (!known)
                return false;
            to = g_data + STAGE + L"\\" + sub;
        } else if (group == "clips") {
            if (rest.find('/') != std::string::npos)
                return false;
            to = clips::dir() + L"\\" + sub;
        } else if (group == "clipmeta") {
            if (rest.find('/') != std::string::npos)
                return false;
            to = g_data + L"\\clips\\" + sub;
        } else if (group == "replays") {
            to = g_data + L"\\replays\\" + sub;
        } else {
            return false;
        }
        return true;
    }

    void make_dirs(const std::wstring& file) {
        for (size_t at = file.find(L'\\', 3); at != std::wstring::npos; at = file.find(L'\\', at + 1))
            CreateDirectoryW(file.substr(0, at).c_str(), nullptr);
    }

    bool run_import(const std::wstring& from, const std::string& password, bool results, bool with_clips, bool with_replays, std::string& err) {
        source_t s;
        std::string manifest;
        if (!open_source(from, password, s, manifest, err)) {
            close_source(s);
            return false;
        }
        json_t m;
        json::parse(manifest, m, err);
        err.clear();
        progress_t p{"import"};
        p.total = (uint64_t)json::num(json::at(m, "bytes"));
        std::set<std::wstring> existing;
        {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((g_data + L"\\replays\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do
                    existing.insert(text::wide(text::lower(text::utf8(fd.cFileName))));
                while (FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
        std::wstring stage = g_data + STAGE;
        {
            std::vector<file_t> stale;
            list_dir(stage, "", false, stale);
            for (const file_t& f : stale)
                DeleteFileW(f.path.c_str());
            DeleteFileW((g_data + READY).c_str());
            RemoveDirectoryW(stage.c_str());
        }
        if (results)
            CreateDirectoryW(stage.c_str(), nullptr);
        bool ok = true;
        int written = 0, skipped = 0;
        std::vector<char> buf(1 << 20);
        for (;;) {
            uint8_t type = 0;
            uint16_t n = 0;
            uint64_t size = 0;
            if (!s.get(&type, 1) || !s.get(&n, 2)) {
                ok = false;
                break;
            }
            std::string name(n, '\0');
            if ((n && !s.get(name.data(), n)) || !s.get(&size, 8)) {
                ok = false;
                break;
            }
            if (type == 2) {
                uint32_t crc;
                ok = s.get(&crc, 4) && s.done();
                break;
            }
            std::wstring to;
            std::string group;
            if (type != 1 || !place(name, to, group)) {
                ok = false;
                s.err = "damaged";
                break;
            }
            bool want = (group == "data" && results) || ((group == "clips" || group == "clipmeta") && with_clips) || (group == "replays" && with_replays);
            if (want && group != "data" && GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES)
                want = false;
            if (want && group == "replays") {
                std::string first = name.substr(8, name.find('/', 8) == std::string::npos ? std::string::npos : name.find('/', 8) - 8);
                bool folder = name.find('/', 8) != std::string::npos;
                if (folder && existing.count(text::wide(text::lower(first))))
                    want = false;
            }
            FILE* out = nullptr;
            std::wstring part = to + L".part";
            if (want) {
                make_dirs(to);
                out = _wfopen(part.c_str(), L"wb");
                if (!out) {
                    ok = false;
                    err = "cant write " + name;
                    break;
                }
            }
            uint64_t left = size;
            uint32_t crc = 0;
            while (left && !g_cancel) {
                size_t k = (size_t)std::min<uint64_t>(left, buf.size());
                if (!s.get(buf.data(), k))
                    break;
                crc = store::crc32c(crc, buf.data(), k);
                if (out && fwrite(buf.data(), 1, k, out) != k) {
                    err = "cant write " + name;
                    break;
                }
                left -= k;
                p.add(k);
            }
            uint32_t want_crc = 0;
            bool good = !left && err.empty() && s.get(&want_crc, 4) && want_crc == crc;
            if (out) {
                good = fclose(out) == 0 && good;
                if (good && MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING))
                    written++;
                else
                    DeleteFileW(part.c_str());
            } else {
                skipped++;
            }
            if (!good) {
                ok = false;
                if (g_cancel)
                    err = "cancelled";
                break;
            }
        }
        if (!ok && err.empty())
            err = s.err.empty() ? "damaged" : s.err;
        close_source(s);
        if (results) {
            if (ok) {
                FILE* f = _wfopen((g_data + READY).c_str(), L"wb");
                ok = f != nullptr;
                if (f)
                    fclose(f);
            }
            if (!ok) {
                std::vector<file_t> left;
                list_dir(stage, "", false, left);
                for (const file_t& f : left)
                    DeleteFileW(f.path.c_str());
                DeleteFileW((g_data + READY).c_str());
                RemoveDirectoryW(stage.c_str());
            }
        }
        dbg::print("[backup] import %s: %d files written, %d skipped%s", ok ? "done" : "failed", written, skipped, ok ? "" : (", " + err).c_str());
        return ok;
    }

    bool launch(std::function<void()> fn) {
        if (g_busy.exchange(true))
            return false;
        if (g_worker.joinable())
            g_worker.join();
        g_cancel = false;
        g_worker = std::thread([fn] {
            SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
            fn();
            g_busy = false;
        });
        return true;
    }

    void start_export(const std::wstring& to, bool with_clips, bool with_replays, const std::string& password, const std::string& hint) {
        launch([=] {
            std::string err;
            uint64_t bytes = 0;
            bool ok = run_export(to, with_clips, with_replays, password, hint, err);
            if (ok)
                bytes = size_of(to);
            if (ok)
                post("exported", ",\"path\":" + q(text::utf8(to)) + ",\"bytes\":" + std::to_string(bytes));
            else
                post(err == "cancelled" ? "idle" : "failed", ",\"err\":" + q(err));
        });
    }

    void start_open(const std::wstring& from, const std::string& password) {
        launch([=] {
            source_t s;
            std::string manifest, err;
            bool ok = open_source(from, password, s, manifest, err);
            close_source(s);
            if (!ok) {
                post(err == "wrong password" ? "locked" : "bad", ",\"path\":" + q(text::utf8(from)) + ",\"err\":" + q(err));
                return;
            }
            post("ready", ",\"path\":" + q(text::utf8(from)) + ",\"manifest\":" + manifest);
        });
    }

    void start_import(const std::wstring& from, const std::string& password, bool results, bool with_clips, bool with_replays) {
        launch([=] {
            std::string err;
            bool ok = run_import(from, password, results, with_clips, with_replays, err);
            if (ok)
                post("imported", std::string(",\"restart\":") + (results ? "true" : "false"));
            else
                post(err == "cancelled" ? "idle" : "failed", ",\"err\":" + q(err));
        });
    }

    void cancel() {
        g_cancel = true;
    }

    void init(const std::wstring& data_dir) {
        g_data = data_dir;
    }

    void cleanup() {
        g_cancel = true;
        if (g_worker.joinable())
            g_worker.join();
    }

    void apply_pending(const std::wstring& data_dir) {
        if (GetFileAttributesW((data_dir + READY).c_str()) == INVALID_FILE_ATTRIBUTES)
            return;
        time_t now = time(nullptr);
        tm t;
        localtime_s(&t, &now);
        wchar_t stamp[32];
        wcsftime(stamp, 32, L"%Y-%m-%d %H-%M-%S", &t);
        std::wstring keep = data_dir + L"\\before import " + stamp;
        CreateDirectoryW(keep.c_str(), nullptr);
        std::vector<std::string> names(std::begin(TEXT_PARTS), std::end(TEXT_PARTS));
        names.insert(names.end(), std::begin(STORE_PARTS), std::end(STORE_PARTS));
        int moved = 0;
        for (const std::string& name : names) {
            std::wstring staged = data_dir + STAGE + L"\\" + text::wide(name);
            if (GetFileAttributesW(staged.c_str()) == INVALID_FILE_ATTRIBUTES)
                continue;
            for (const std::string& n : {name, name + ".idx"}) {
                std::wstring cur = data_dir + L"\\" + text::wide(n);
                if (GetFileAttributesW(cur.c_str()) != INVALID_FILE_ATTRIBUTES)
                    MoveFileExW(cur.c_str(), (keep + L"\\" + text::wide(n)).c_str(), MOVEFILE_REPLACE_EXISTING);
            }
            if (MoveFileExW(staged.c_str(), (data_dir + L"\\" + text::wide(name)).c_str(), MOVEFILE_REPLACE_EXISTING))
                moved++;
        }
        DeleteFileW((data_dir + READY).c_str());
        RemoveDirectoryW((data_dir + STAGE).c_str());
        dbg::print("[backup] import applied, %d files, the previous data is in \"%s\"", moved, text::utf8(keep).c_str());
    }
}
