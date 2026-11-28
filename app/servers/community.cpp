#include "pch.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <shellapi.h>

#include "dbg.h"
#include "demos/finder.h"
#include "json/json.h"
#include "platform/window.h"
#include "servers/community.h"
#include "text.h"

namespace community {
    const DWORD INFO_WAIT_MS = 1500;
    const int CS2_APP = 730;
    const char RUNGAME[] = "steam://rungame/730/76561202255233023/";
    const char* DEFAULTS[] = {
        "51.75.54.238:27015", "51.75.54.238:21337", "185.242.115.38:21337", "185.242.115.38:27045", "152.233.60.5:26715", "51.68.155.80:27039",
    };
    const char INFO_QUERY[] = "\xFF\xFF\xFF\xFFTSource Engine Query";
    const char PLAYERS_QUERY[] = "\xFF\xFF\xFF\xFFU\xFF\xFF\xFF\xFF";

    struct info_t {
        bool ok = false;
        std::string name;
        std::string map;
        std::string tags;
        int app = 0;
        int players = 0;
        int max = 0;
        int bots = 0;
        int ping = 0;
        bool lock = false;
        bool vac = false;
    };

    struct target_t {
        std::string addr;
        sockaddr_in sa = {};
        bool resolved = false;
        int64_t sent = 0;
        int tries = 0;
        info_t info;
    };

    struct job_t {
        int kind;
        std::vector<std::string> addrs;
    };

    struct visit_t {
        int64_t at = 0;
        std::string addr;
        std::string name;
    };

    enum { JOB_REFRESH, JOB_IMPORT, JOB_PROBE };

    const size_t MAX_PROBE = 200;
    const size_t MAX_VISITS = 100;

    std::wstring g_file;
    std::wstring g_visits_file;
    std::vector<visit_t> g_visits;
    std::vector<std::string> g_list;
    std::mutex g_mu;
    std::condition_variable g_cv;
    std::deque<job_t> g_jobs;
    std::thread g_worker;
    bool g_quit = false;
    bool g_wsa = false;

    std::string clean(const std::string& s) {
        return text::utf8(text::wide(s));
    }

    int64_t now_us() {
        LARGE_INTEGER f, c;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&c);
        return c.QuadPart * 1000000 / f.QuadPart;
    }

    std::string normal(std::string s) {
        auto trim = [](std::string& v) {
            while (!v.empty() && strchr(" \t\r\n;\"'", v.back()))
                v.pop_back();
            size_t i = 0;
            while (i < v.size() && strchr(" \t\r\n\"'", v[i]))
                i++;
            v.erase(0, i);
        };
        trim(s);
        std::string low = text::lower(s);
        for (const char* p : {"steam://connect/", "connect "}) {
            size_t n = strlen(p);
            if (low.compare(0, n, p) == 0) {
                s.erase(0, n);
                break;
            }
        }
        trim(s);
        size_t slash = s.find('/');
        if (slash != std::string::npos)
            s.erase(slash);
        size_t colon = s.rfind(':');
        std::string host = colon == std::string::npos ? s : s.substr(0, colon);
        std::string port = colon == std::string::npos ? "27015" : s.substr(colon + 1);
        if (host.empty() || host.size() > 253 || port.empty() || port.size() > 5)
            return {};
        for (char c : host)
            if (!isalnum((unsigned char)c) && c != '.' && c != '-')
                return {};
        for (char c : port)
            if (!isdigit((unsigned char)c))
                return {};
        int p = atoi(port.c_str());
        if (p < 1 || p > 65535)
            return {};
        return text::lower(host) + ":" + std::to_string(p);
    }

    bool resolve(target_t& t) {
        size_t colon = t.addr.rfind(':');
        if (colon == std::string::npos)
            return false;
        addrinfo hints = {};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(t.addr.substr(0, colon).c_str(), t.addr.substr(colon + 1).c_str(), &hints, &res) != 0 || !res)
            return false;
        t.sa = *(sockaddr_in*)res->ai_addr;
        freeaddrinfo(res);
        return t.resolved = true;
    }

    struct reader_t {
        const unsigned char* p;
        size_t n;
        size_t at = 0;
        bool bad = false;

        int byte() {
            if (at >= n)
                return bad = true, 0;
            return p[at++];
        }
        int u16() {
            if (at + 2 > n)
                return bad = true, 0;
            int v = p[at] | p[at + 1] << 8;
            at += 2;
            return v;
        }
        std::string str() {
            size_t e = at;
            while (e < n && p[e])
                e++;
            if (e >= n)
                return bad = true, std::string();
            std::string s((const char*)p + at, e - at);
            at = e + 1;
            return s;
        }
    };

    bool parse_info(const std::string& pkt, info_t& out) {
        reader_t r{(const unsigned char*)pkt.data(), pkt.size()};
        r.at = 5;
        r.byte();
        out.name = clean(r.str());
        out.map = clean(r.str());
        r.str();
        r.str();
        out.app = r.u16();
        out.players = r.byte();
        out.max = r.byte();
        out.bots = r.byte();
        r.byte();
        r.byte();
        out.lock = r.byte() != 0;
        out.vac = r.byte() != 0;
        r.str();
        if (r.bad)
            return false;
        if (r.at < r.n) {
            int edf = r.byte();
            if (edf & 0x80)
                r.u16();
            if (edf & 0x10)
                r.at += 8;
            if (edf & 0x40) {
                r.u16();
                r.str();
            }
            if (edf & 0x20)
                out.tags = clean(r.str());
        }
        out.players = std::max(0, out.players - out.bots);
        return out.ok = true;
    }

    bool same(const sockaddr_in& a, const sockaddr_in& b) {
        return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
    }

    bool wait_read(SOCKET s, int64_t until_us) {
        int64_t left = until_us - now_us();
        if (left <= 0)
            return false;
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s, &set);
        timeval tv = {(long)(left / 1000000), (long)(left % 1000000)};
        return select(0, &set, nullptr, nullptr, &tv) > 0;
    }

    void query(std::vector<target_t>& targets) {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET)
            return;
        std::string q(INFO_QUERY, sizeof(INFO_QUERY));
        for (target_t& t : targets) {
            if (!t.resolved && !resolve(t))
                continue;
            t.sent = now_us();
            sendto(s, q.data(), (int)q.size(), 0, (sockaddr*)&t.sa, sizeof(t.sa));
        }
        int64_t until = now_us() + INFO_WAIT_MS * 1000;
        char buf[1400];
        while (wait_read(s, until)) {
            sockaddr_in from = {};
            int len = sizeof(from);
            int n = recvfrom(s, buf, sizeof(buf), 0, (sockaddr*)&from, &len);
            if (n < 5)
                continue;
            int64_t at = now_us();
            for (target_t& t : targets) {
                if (!t.resolved || t.info.ok || !same(t.sa, from))
                    continue;
                std::string pkt(buf, n);
                if (pkt[4] == 'A' && n >= 9 && t.tries < 2) {
                    std::string again = q + pkt.substr(5, 4);
                    t.tries++;
                    t.sent = now_us();
                    sendto(s, again.data(), (int)again.size(), 0, (sockaddr*)&t.sa, sizeof(t.sa));
                } else if (pkt[4] == 'I' && parse_info(pkt, t.info)) {
                    t.info.ping = (int)((at - t.sent + 500) / 1000);
                }
                break;
            }
            if (std::all_of(targets.begin(), targets.end(), [](const target_t& t) { return !t.resolved || t.info.ok; }))
                break;
        }
        closesocket(s);
    }

    std::string info_json(const std::string& addr, const info_t& i) {
        std::string j = "{\"addr\":\"" + json::escape(addr) + "\",\"ok\":" + (i.ok ? "true" : "false");
        if (i.ok)
            j += ",\"name\":\"" + json::escape(i.name) + "\",\"map\":\"" + json::escape(i.map) + "\",\"tags\":\"" + json::escape(i.tags) +
                 "\",\"players\":" + std::to_string(i.players) + ",\"max\":" + std::to_string(i.max) + ",\"bots\":" + std::to_string(i.bots) +
                 ",\"ping\":" + std::to_string(i.ping) + ",\"lock\":" + (i.lock ? "true" : "false") + ",\"vac\":" + (i.vac ? "true" : "false");
        return j + "}";
    }

    void save() {
        FILE* f = _wfopen(g_file.c_str(), L"wb");
        if (!f) {
            dbg::print("[servers] can't write the server list");
            return;
        }
        for (const std::string& a : g_list)
            fprintf(f, "%s\n", a.c_str());
        fclose(f);
    }

    std::vector<std::string> saved() {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_list;
    }

    void run_refresh() {
        std::vector<target_t> targets;
        for (const std::string& a : saved()) {
            target_t t;
            t.addr = a;
            targets.push_back(t);
        }
        query(targets);
        std::string j = "{\"type\":\"servers\",\"items\":[";
        int up = 0;
        for (size_t i = 0; i < targets.size(); i++) {
            j += (i ? "," : "") + info_json(targets[i].addr, targets[i].info);
            up += targets[i].info.ok;
        }
        window::post_json(j + "]}");
        dbg::print("[servers] %d of %d servers answered", up, (int)targets.size());
    }

    void run_probe(const std::vector<std::string>& addrs) {
        std::vector<target_t> targets;
        for (const std::string& a : addrs) {
            target_t t;
            t.addr = a;
            targets.push_back(t);
        }
        query(targets);
        std::string j = "{\"type\":\"server_probe\",\"items\":[";
        for (size_t i = 0; i < targets.size(); i++)
            j += (i ? "," : "") + info_json(targets[i].addr, targets[i].info);
        window::post_json(j + "]}");
    }

    void save_visits() {
        FILE* f = _wfopen(g_visits_file.c_str(), L"wb");
        if (!f)
            return;
        for (const visit_t& v : g_visits)
            fprintf(f, "%lld\t%s\t%s\n", (long long)v.at, v.addr.c_str(), v.name.c_str());
        fclose(f);
    }

    void load_visits() {
        FILE* f = _wfopen(g_visits_file.c_str(), L"rb");
        if (!f)
            return;
        char line[600];
        while (fgets(line, sizeof(line), f) && g_visits.size() < MAX_VISITS) {
            std::string s = line;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
                s.pop_back();
            size_t a = s.find('\t');
            size_t b = a == std::string::npos ? a : s.find('\t', a + 1);
            if (b == std::string::npos)
                continue;
            visit_t v;
            v.at = _atoi64(s.substr(0, a).c_str());
            v.addr = normal(s.substr(a + 1, b - a - 1));
            v.name = s.substr(b + 1);
            if (!v.addr.empty())
                g_visits.push_back(v);
        }
        fclose(f);
    }

    void post_visits() {
        std::string j = "{\"type\":\"server_history\",\"items\":[";
        std::lock_guard<std::mutex> lock(g_mu);
        for (size_t i = 0; i < g_visits.size(); i++)
            j += std::string(i ? "," : "") + "{\"addr\":\"" + json::escape(g_visits[i].addr) + "\",\"name\":\"" + json::escape(g_visits[i].name) +
                 "\",\"at\":" + std::to_string(g_visits[i].at) + "}";
        window::post_json(j + "]}");
    }

    std::vector<std::string> steam_favourites() {
        std::vector<std::string> out;
        std::wstring root = text::wide(finder::steam_root());
        if (root.empty())
            return out;
        std::vector<std::wstring> files;
        uint64_t me = finder::current_user();
        const uint64_t BASE = 76561197960265728ull;
        if (me > BASE)
            files.push_back(root + L"\\userdata\\" + std::to_wstring(me - BASE) + L"\\7\\remote\\serverbrowser_hist.vdf");
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((root + L"\\userdata\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY && fd.cFileName[0] != L'.')
                    files.push_back(root + L"\\userdata\\" + fd.cFileName + L"\\7\\remote\\serverbrowser_hist.vdf");
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        for (const std::wstring& path : files) {
            FILE* f = _wfopen(path.c_str(), L"rb");
            if (!f)
                continue;
            std::string body;
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && body.size() < (1 << 20))
                body.append(buf, n);
            fclose(f);
            size_t end = body.find("\"history\"");
            for (size_t at = body.find("\"address\""); at != std::string::npos && at < end; at = body.find("\"address\"", at + 9)) {
                size_t a = body.find('"', at + 9);
                size_t b = a == std::string::npos ? a : body.find('"', a + 1);
                if (b == std::string::npos)
                    break;
                std::string addr = normal(body.substr(a + 1, b - a - 1));
                if (!addr.empty() && std::find(out.begin(), out.end(), addr) == out.end())
                    out.push_back(addr);
            }
        }
        return out;
    }

    void run_import() {
        std::vector<std::string> have = saved();
        std::vector<target_t> targets;
        for (const std::string& a : steam_favourites())
            if (std::find(have.begin(), have.end(), a) == have.end()) {
                target_t t;
                t.addr = a;
                targets.push_back(t);
            }
        query(targets);
        int added = 0;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            for (const target_t& t : targets)
                if (t.info.ok && t.info.app == CS2_APP && std::find(g_list.begin(), g_list.end(), t.addr) == g_list.end()) {
                    g_list.push_back(t.addr);
                    added++;
                }
            if (added)
                save();
        }
        dbg::print("[servers] steam favourites: %d new, %d added", (int)targets.size(), added);
        window::post_json("{\"type\":\"server_import\",\"added\":" + std::to_string(added) + "}");
        run_refresh();
    }

    void worker() {
        std::unique_lock<std::mutex> lock(g_mu);
        while (!g_quit) {
            g_cv.wait(lock, [] { return g_quit || !g_jobs.empty(); });
            if (g_quit)
                break;
            job_t job = g_jobs.front();
            g_jobs.pop_front();
            lock.unlock();
            if (job.kind == JOB_REFRESH)
                run_refresh();
            else if (job.kind == JOB_IMPORT)
                run_import();
            else if (job.kind == JOB_PROBE)
                run_probe(job.addrs);
            lock.lock();
        }
    }

    void queue(int kind, const std::vector<std::string>& addrs = {}) {
        std::lock_guard<std::mutex> lock(g_mu);
        for (job_t& j : g_jobs)
            if (j.kind == kind) {
                j.addrs = addrs;
                return;
            }
        g_jobs.push_back({kind, addrs});
        g_cv.notify_one();
    }

    void init(const std::wstring& data_dir) {
        WSADATA wsa;
        g_wsa = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
        g_file = data_dir + L"\\servers.txt";
        g_visits_file = data_dir + L"\\server_history.txt";
        load_visits();
        bool fresh = true;
        if (FILE* f = _wfopen(g_file.c_str(), L"rb")) {
            fresh = false;
            char line[300];
            while (fgets(line, sizeof(line), f)) {
                std::string a = normal(line);
                if (!a.empty() && std::find(g_list.begin(), g_list.end(), a) == g_list.end())
                    g_list.push_back(a);
            }
            fclose(f);
        }
        if (fresh) {
            for (const char* a : DEFAULTS)
                g_list.push_back(a);
            save();
        }
        g_worker = std::thread(worker);
        if (fresh)
            queue(JOB_IMPORT);
    }

    void cleanup() {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_quit = true;
            g_cv.notify_all();
        }
        if (g_worker.joinable())
            g_worker.join();
        if (g_wsa)
            WSACleanup();
    }

    void refresh() {
        queue(JOB_REFRESH);
    }

    void add(const std::string& text) {
        std::string a = normal(text);
        std::string why;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (a.empty())
                why = "bad";
            else if (std::find(g_list.begin(), g_list.end(), a) != g_list.end())
                why = "dup";
            else {
                g_list.insert(g_list.begin(), a);
                save();
            }
        }
        window::post_json("{\"type\":\"server_added\",\"addr\":\"" + json::escape(a) + "\",\"why\":\"" + why + "\"}");
        if (why.empty()) {
            dbg::print("[servers] added a server");
            refresh();
        }
    }

    void remove(const std::string& addr) {
        std::lock_guard<std::mutex> lock(g_mu);
        auto it = std::find(g_list.begin(), g_list.end(), addr);
        if (it == g_list.end())
            return;
        g_list.erase(it);
        save();
    }

    void import_steam() {
        queue(JOB_IMPORT);
    }

    void probe(const std::vector<std::string>& addrs) {
        std::vector<std::string> list;
        for (const std::string& a : addrs) {
            std::string n = normal(a);
            if (!n.empty() && list.size() < MAX_PROBE)
                list.push_back(n);
        }
        if (!list.empty())
            queue(JOB_PROBE, list);
    }

    void history() {
        post_visits();
    }

    void join(const std::string& addr, const std::string& name) {
        std::string a = normal(addr);
        if (a.empty())
            return;
        std::wstring uri = text::wide(std::string(RUNGAME) + "+connect%20" + a);
        ShellExecuteW(window::handle(), L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        dbg::print("[servers] join");
        {
            std::lock_guard<std::mutex> lock(g_mu);
            std::string clean_name;
            for (char c : name)
                clean_name += c == '\t' || c == '\n' || c == '\r' ? ' ' : c;
            g_visits.erase(std::remove_if(g_visits.begin(), g_visits.end(), [&](const visit_t& v) { return v.addr == a; }), g_visits.end());
            g_visits.insert(g_visits.begin(), {(int64_t)time(nullptr), a, clean_name.substr(0, 200)});
            if (g_visits.size() > MAX_VISITS)
                g_visits.resize(MAX_VISITS);
            save_visits();
        }
        post_visits();
    }
}
