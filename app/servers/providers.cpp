#include "pch.h"

#include "dbg.h"
#include "json/json.h"
#include "platform/net.h"
#include "platform/window.h"
#include "servers/providers.h"
#include "text.h"

namespace providers {
    const wchar_t WARMUP_URL[] = L"https://warmupserver.net/api/servercards/query.php";
    const wchar_t CYBERSHOKE_URL[] = L"https://cybershoke.net/api/api/v2/main/data";
    const uint64_t FRESH_MS = 5 * 60 * 1000;
    const char* CS2_GAME = "2";

    struct server_t {
        std::string addr;
        std::string name;
        std::string map;
        std::string mode;
        std::string provider;
        std::string city;
        int players = 0;
        int max = 0;
    };

    std::mutex g_mu;
    std::condition_variable g_cv;
    std::thread g_worker;
    bool g_quit = false;
    bool g_want = false;
    uint64_t g_fetched = 0;
    std::string g_last;

    int num(const json_t* v) {
        return (int)json::num(v, 0);
    }

    std::string title(std::string s) {
        bool up = true;
        for (char& c : s) {
            if (c == '_' || c == '-')
                c = ' ';
            c = up ? (char)toupper((unsigned char)c) : c;
            up = c == ' ';
        }
        return s;
    }

    bool warmup(std::vector<server_t>& out) {
        std::string body;
        json_t root;
        std::string err;
        if (!net::get(WARMUP_URL, body, nullptr, nullptr, nullptr, true) || !json::parse(body, root, err))
            return false;
        const json_t* cards = json::at(root, "cards");
        if (!cards || cards->kind != jk_arr)
            return false;
        for (const json_t& c : cards->arr) {
            server_t s;
            s.addr = json::str(json::at(c, "ip"));
            if (s.addr.empty())
                continue;
            const json_t* live = json::at(c, "live");
            s.name = live ? json::str(json::at(*live, "server_hostname")) : "";
            if (s.name.empty())
                s.name = "WarmupServer " + json::str(json::at(c, "city")) + " " + json::str(json::at(c, "mode"));
            s.map = json::str(json::at(c, "map"));
            s.mode = json::str(json::at(c, "mode"));
            s.city = json::str(json::at(c, "city"));
            s.provider = "warmup";
            s.max = num(json::at(c, "slots_configured"));
            if (live) {
                s.players = num(json::at(*live, "server_current_users")) - num(json::at(*live, "server_current_bots"));
                if (int shown = num(json::at(*live, "server_total_shown_slots")))
                    s.max = shown;
            }
            out.push_back(s);
        }
        return true;
    }

    bool cybershoke(std::vector<server_t>& out) {
        std::string body;
        json_t root;
        std::string err;
        if (!net::get(CYBERSHOKE_URL, body, nullptr, nullptr, nullptr, true) || !json::parse(body, root, err))
            return false;
        const json_t* data = json::at(root, "data");
        const json_t* mods = data ? json::at(*data, "modules") : nullptr;
        const json_t* srv = mods ? json::at(*mods, "servers") : nullptr;
        const json_t* d = srv ? json::at(*srv, "data") : nullptr;
        const json_t* all = d ? json::at(*d, "servers") : nullptr;
        const json_t* game = all ? json::at(*all, CS2_GAME) : nullptr;
        const json_t* modes = d ? json::at(*d, "modes") : nullptr;
        const json_t* names = modes ? json::at(*modes, CS2_GAME) : nullptr;
        if (!game || game->kind != jk_obj)
            return false;
        for (const auto& [mode, cats] : game->obj) {
            std::string label = mode;
            if (names)
                if (const json_t* m = json::at(*names, mode))
                    label = json::str(json::at(*m, "name"), mode);
            for (const auto& [cat, list] : cats.obj) {
                if (list.kind != jk_arr)
                    continue;
                for (const json_t& c : list.arr) {
                    server_t s;
                    std::string ip = json::str(json::at(c, "ip"));
                    int port = num(json::at(c, "port"));
                    if (ip.empty() || port <= 0)
                        continue;
                    s.addr = ip + ":" + std::to_string(port);
                    std::string alt = json::str(json::at(c, "name_alt"));
                    s.name = "CYBERSHOKE " + label + " #" + std::to_string(num(json::at(c, "num"))) + (cat.empty() ? "" : " " + cat) + (alt.empty() ? "" : " " + alt);
                    s.map = json::str(json::at(c, "map"));
                    s.mode = mode;
                    s.city = title(json::str(json::at(c, "location")));
                    s.provider = "cybershoke";
                    s.players = num(json::at(c, "players"));
                    s.max = num(json::at(c, "maxplayers"));
                    out.push_back(s);
                }
            }
        }
        return true;
    }

    std::string to_json(const std::vector<server_t>& list, const std::vector<std::string>& failed) {
        std::string j = "{\"type\":\"explore\",\"failed\":[";
        for (size_t i = 0; i < failed.size(); i++)
            j += (i ? ",\"" : "\"") + failed[i] + "\"";
        j += "],\"items\":[";
        for (size_t i = 0; i < list.size(); i++) {
            const server_t& s = list[i];
            j += std::string(i ? "," : "") + "{\"addr\":\"" + json::escape(s.addr) + "\",\"name\":\"" + json::escape(s.name) + "\",\"map\":\"" + json::escape(s.map) +
                 "\",\"mode\":\"" + json::escape(s.mode) + "\",\"provider\":\"" + s.provider + "\",\"city\":\"" + json::escape(s.city) +
                 "\",\"players\":" + std::to_string(std::max(0, s.players)) + ",\"max\":" + std::to_string(s.max) + "}";
        }
        return j + "]}";
    }

    void fetch() {
        std::vector<server_t> list;
        std::vector<std::string> failed;
        uint64_t t = GetTickCount64();
        if (!warmup(list))
            failed.push_back("warmup");
        size_t w = list.size();
        if (!cybershoke(list))
            failed.push_back("cybershoke");
        std::set<std::string> seen;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const server_t& s) { return !seen.insert(s.addr).second; }), list.end());
        dbg::print("[providers] %d warmupserver, %d cybershoke servers in %llu ms%s", (int)w, (int)(list.size() - w), GetTickCount64() - t, failed.empty() ? "" : ", some failed");
        std::string j = to_json(list, failed);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (failed.size() < 2) {
                g_last = j;
                g_fetched = GetTickCount64();
            }
        }
        window::post_json(j);
    }

    void worker() {
        std::unique_lock<std::mutex> lock(g_mu);
        while (!g_quit) {
            g_cv.wait(lock, [] { return g_quit || g_want; });
            if (g_quit)
                break;
            g_want = false;
            lock.unlock();
            fetch();
            lock.lock();
        }
    }

    void init() {
        g_worker = std::thread(worker);
    }

    void cleanup() {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_quit = true;
            g_cv.notify_all();
        }
        if (g_worker.joinable())
            g_worker.join();
    }

    void refresh(bool force) {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!force && !g_last.empty() && GetTickCount64() - g_fetched < FRESH_MS) {
            window::post_json(g_last);
            return;
        }
        g_want = true;
        g_cv.notify_one();
    }
}
