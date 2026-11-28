#include "pch.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <netfw.h>
#include <shellapi.h>

#include "dbg.h"
#include "json/json.h"
#include "platform/net.h"
#include "platform/window.h"
#include "servers/regions.h"
#include "text.h"

namespace regions {
    const wchar_t SDR_URL[] = L"https://api.steampowered.com/ISteamApps/GetSDRConfig/v1/?appid=730";
    const wchar_t RULE[] = L"cs2voice blocked regions";
    const int64_t CACHE_S = 24 * 3600;
    const DWORD PING_WAIT_MS = 1000;
    const size_t PINGS_PER_REGION = 4;
    const DWORD ELEVATED_WAIT_MS = 60 * 1000;

    struct group_t {
        std::string id;
        std::string city;
        std::string country;
        std::vector<std::string> ips;
        int ping = -1;
    };

    struct job_t {
        bool block;
        std::vector<std::string> ids;
    };

    std::wstring g_cache;
    std::vector<group_t> g_groups;
    std::mutex g_mu;
    std::condition_variable g_cv;
    std::deque<job_t> g_jobs;
    std::thread g_worker;
    bool g_quit = false;

    bool read_file(const std::wstring& path, std::string& out) {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f)
            return false;
        char buf[8192];
        size_t n;
        out.clear();
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            out.append(buf, n);
        fclose(f);
        return true;
    }

    int64_t age_s(const std::wstring& path) {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
            return -1;
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER x, y;
        x.LowPart = now.dwLowDateTime;
        x.HighPart = now.dwHighDateTime;
        y.LowPart = a.ftLastWriteTime.dwLowDateTime;
        y.HighPart = a.ftLastWriteTime.dwHighDateTime;
        return (int64_t)(x.QuadPart - y.QuadPart) / 10000000;
    }

    std::string config() {
        std::string body;
        int64_t age = age_s(g_cache);
        if (age >= 0 && age < CACHE_S && read_file(g_cache, body))
            return body;
        std::string fresh;
        if (net::get(SDR_URL, fresh) && fresh.find("\"pops\"") != std::string::npos) {
            if (FILE* f = _wfopen(g_cache.c_str(), L"wb")) {
                fwrite(fresh.data(), 1, fresh.size(), f);
                fclose(f);
            }
            return fresh;
        }
        dbg::print("[regions] can't download the relay list%s", read_file(g_cache, body) ? ", using the old one" : "");
        return body;
    }

    void place(const std::string& desc, std::string& city, std::string& country) {
        std::string d = desc;
        if (d.compare(0, 11, "Datapacket ") == 0)
            d.erase(0, 11);
        size_t open = d.rfind(" (");
        if (open != std::string::npos && d.back() == ')') {
            country = d.substr(open + 2, d.size() - open - 3);
            d.erase(open);
        }
        size_t dash = d.find(" - ");
        if (dash != std::string::npos)
            d.erase(dash);
        city = d;
    }

    std::vector<group_t> load() {
        std::vector<group_t> out;
        json_t root;
        std::string err;
        if (!json::parse(config(), root, err))
            return out;
        const json_t* pops = json::at(root, "pops");
        if (!pops || pops->kind != jk_obj)
            return out;
        for (const auto& [id, pop] : pops->obj) {
            std::string desc = json::str(json::at(pop, "desc"));
            const json_t* relays = json::at(pop, "relays");
            if (!relays || relays->kind != jk_arr || relays->arr.empty() || desc.find("(China)") != std::string::npos)
                continue;
            std::string city, country;
            place(desc, city, country);
            auto it = std::find_if(out.begin(), out.end(), [&](const group_t& g) { return g.city == city; });
            if (it == out.end()) {
                out.push_back({id, city, country});
                it = out.end() - 1;
            } else if (id.size() < it->id.size()) {
                it->id = id;
            }
            for (const json_t& r : relays->arr) {
                std::string ip = json::str(json::at(r, "ipv4"));
                in_addr a;
                if (inet_pton(AF_INET, ip.c_str(), &a) == 1 && std::find(it->ips.begin(), it->ips.end(), ip) == it->ips.end())
                    it->ips.push_back(ip);
            }
        }
        return out;
    }

    int ping(const std::vector<std::string>& ips) {
        HANDLE h = IcmpCreateFile();
        if (h == INVALID_HANDLE_VALUE)
            return -1;
        int best = -1;
        char data[32] = "cs2voice";
        char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 8];
        for (size_t i = 0; i < ips.size() && i < PINGS_PER_REGION; i++) {
            in_addr a;
            if (inet_pton(AF_INET, ips[i].c_str(), &a) != 1)
                continue;
            if (IcmpSendEcho(h, a.S_un.S_addr, data, sizeof(data), nullptr, reply, sizeof(reply), PING_WAIT_MS) > 0) {
                ICMP_ECHO_REPLY* r = (ICMP_ECHO_REPLY*)reply;
                if (r->Status == IP_SUCCESS && (best < 0 || (int)r->RoundTripTime < best))
                    best = (int)r->RoundTripTime;
            }
        }
        IcmpCloseHandle(h);
        return best;
    }

    std::set<std::string> blocked_ips() {
        std::set<std::string> out;
        INetFwPolicy2* policy = nullptr;
        INetFwRules* rules = nullptr;
        INetFwRule* rule = nullptr;
        BSTR name = SysAllocString(RULE);
        BSTR addrs = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2), (void**)&policy)) &&
            SUCCEEDED(policy->get_Rules(&rules)) && SUCCEEDED(rules->Item(name, &rule)) && SUCCEEDED(rule->get_RemoteAddresses(&addrs)) && addrs) {
            std::string all = text::utf8(addrs);
            size_t at = 0;
            while (at < all.size()) {
                size_t comma = all.find(',', at);
                std::string one = all.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                size_t slash = one.find('/');
                if (slash != std::string::npos)
                    one.erase(slash);
                if (!one.empty())
                    out.insert(one);
                if (comma == std::string::npos)
                    break;
                at = comma + 1;
            }
        }
        if (addrs)
            SysFreeString(addrs);
        SysFreeString(name);
        if (rule)
            rule->Release();
        if (rules)
            rules->Release();
        if (policy)
            policy->Release();
        return out;
    }

    void post_state(const std::string& failed = {}) {
        std::set<std::string> blocked = blocked_ips();
        std::lock_guard<std::mutex> lock(g_mu);
        std::string j = "{\"type\":\"regions\",\"failed\":\"" + json::escape(failed) + "\",\"items\":[";
        bool first = true;
        for (const group_t& g : g_groups) {
            size_t hit = 0;
            for (const std::string& ip : g.ips)
                hit += blocked.count(ip);
            j += std::string(first ? "" : ",") + "{\"id\":\"" + json::escape(g.id) + "\",\"city\":\"" + json::escape(g.city) + "\",\"country\":\"" +
                 json::escape(g.country) + "\",\"ping\":" + std::to_string(g.ping) + ",\"blocked\":" + (hit ? "true" : "false") +
                 ",\"partial\":" + (hit && hit < g.ips.size() ? "true" : "false") + "}";
            first = false;
        }
        window::post_json(j + "]}");
    }

    void run_refresh() {
        std::vector<group_t> groups = load();
        std::vector<std::thread> pings;
        for (group_t& g : groups)
            pings.emplace_back([&g] { g.ping = ping(g.ips); });
        for (std::thread& t : pings)
            t.join();
        int up = 0;
        for (const group_t& g : groups)
            up += g.ping >= 0;
        dbg::print("[regions] %d regions, %d answered ping", (int)groups.size(), up);
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_groups = std::move(groups);
        }
        post_state();
    }

    std::wstring system_exe(const wchar_t* name) {
        wchar_t dir[MAX_PATH];
        UINT n = GetSystemDirectoryW(dir, MAX_PATH);
        return n && n < MAX_PATH ? std::wstring(dir) + L"\\" + name : name;
    }

    void run_block(const std::vector<std::string>& ids) {
        std::string list;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            for (const group_t& g : g_groups)
                if (std::find(ids.begin(), ids.end(), g.id) != ids.end())
                    for (const std::string& ip : g.ips)
                        list += (list.empty() ? "" : ",") + ip;
        }
        std::wstring netsh = L"\"" + system_exe(L"netsh.exe") + L"\"";
        std::wstring rule = std::wstring(L"name=\"") + RULE + L"\"";
        std::wstring args = L"/c " + netsh + L" advfirewall firewall delete rule " + rule;
        if (!list.empty())
            args += L" >nul 2>&1 & " + netsh + L" advfirewall firewall add rule " + rule + L" dir=out action=block enable=yes remoteip=" + text::wide(list);
        std::wstring cmd = system_exe(L"cmd.exe");
        SHELLEXECUTEINFOW sei = {sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        sei.hwnd = window::handle();
        sei.lpVerb = L"runas";
        sei.lpFile = cmd.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_HIDE;
        std::string failed;
        if (!ShellExecuteExW(&sei)) {
            failed = GetLastError() == ERROR_CANCELLED ? "cancelled" : "failed";
        } else if (sei.hProcess) {
            WaitForSingleObject(sei.hProcess, ELEVATED_WAIT_MS);
            DWORD code = 1;
            GetExitCodeProcess(sei.hProcess, &code);
            CloseHandle(sei.hProcess);
            if (code != 0 && !list.empty())
                failed = "failed";
        }
        dbg::print("[regions] block %d regions%s%s", (int)ids.size(), failed.empty() ? "" : ": ", failed.c_str());
        post_state(failed);
    }

    void worker() {
        HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::unique_lock<std::mutex> lock(g_mu);
        while (!g_quit) {
            g_cv.wait(lock, [] { return g_quit || !g_jobs.empty(); });
            if (g_quit)
                break;
            job_t job = g_jobs.front();
            g_jobs.pop_front();
            lock.unlock();
            if (job.block)
                run_block(job.ids);
            else
                run_refresh();
            lock.lock();
        }
        lock.unlock();
        if (SUCCEEDED(co))
            CoUninitialize();
    }

    void init(const std::wstring& data_dir) {
        g_cache = data_dir + L"\\relays.json";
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

    void refresh() {
        std::lock_guard<std::mutex> lock(g_mu);
        for (const job_t& j : g_jobs)
            if (!j.block)
                return;
        g_jobs.push_back({false, {}});
        g_cv.notify_one();
    }

    void block(const std::vector<std::string>& ids) {
        std::lock_guard<std::mutex> lock(g_mu);
        g_jobs.push_back({true, ids});
        g_cv.notify_one();
    }
}
