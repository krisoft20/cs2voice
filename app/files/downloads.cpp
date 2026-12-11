#include "pch.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "cs2/gsi.h"
#include "dbg.h"
#include "files/downloads.h"
#include "json/json.h"
#include "parser/demo/bz2x.h"
#include "platform/net.h"
#include "platform/window.h"
#include "text.h"
#include "web/web.h"

namespace downloads
{
    const int MAX_AGE_DAYS = 3;
    const int MAX_PER_CHECK = 3;
    const int FACEIT_LIST_SIZE = 30;
    const size_t FACEIT_ID_LEN = 38; // "1-" + uuid, the demo file name starts with the match id
    const char *DEMO_EXT = ".dem.zst";
    const DWORD FIRST_CHECK_MS = 60 * 1000;
    const DWORD CHECK_EVERY_MS = 10 * 60 * 1000;
    const DWORD AFTER_MATCH_EVERY_MS = 15 * 1000;
    const ULONGLONG AFTER_MATCH_FOR_MS = 20 * 60 * 1000;

    const wchar_t *GCPD_URL = L"https://steamcommunity.com/my/gcpd/730?tab=matchhistorypremier";
    const wchar_t *FACEIT_URL = L"https://www.faceit.com/api/time";

    const char *GCPD_JS = R"JS((async () => {
  if (location.host !== 'steamcommunity.com') return null
  if (/\/login/.test(location.pathname)) return JSON.stringify({ login: false })
  if (typeof g_sessionID === 'undefined') return null
  const out = []
  for (const tab of ['matchhistorypremier', 'matchhistorycompetitivepermap', 'matchhistorywingman']) {
    const html = await (await fetch('/my/gcpd/730?tab=' + tab, { credentials: 'include' })).text()
    const doc = new DOMParser().parseFromString(html, 'text/html')
    for (const left of doc.querySelectorAll('.csgo_scoreboard_inner_left')) {
      const a = left.querySelector('a[href*=".dem.bz2"]')
      if (!a) continue
      const text = left.textContent.replace(/\s+/g, ' ')
      const when = (text.match(/(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) GMT/) || [])[1] || ''
      out.push({ url: a.href, when, tab })
    }
  }
  return JSON.stringify({ login: true, matches: out })
})())JS";

    const char *FACEIT_LIST_JS = R"JS((async () => {
  if (location.host !== 'www.faceit.com' || document.title === 'Just a moment...') return null
  const get = async u => { const r = await fetch(u, { credentials: 'include' }); return r.ok ? r.json() : null }
  const me = await get('/api/users/v1/sessions/me').catch(() => null)
  const p = me && (me.payload || me)
  const uid = p && (p.id || p.guid || p.user_id)
  if (!uid) return JSON.stringify({ login: false })
  const r = await fetch('/api/stats/v1/stats/time/users/' + uid + '/games/cs2?page=0&size=%SIZE%', { credentials: 'include' }).catch(() => null)
  const hist = r && r.ok ? await r.json().catch(() => null) : null
  const why = Array.isArray(hist) ? '' : 'history ' + (r ? 'status ' + r.status : 'request failed')
  const matches = (Array.isArray(hist) ? hist : []).map(m => ({ id: m.matchId, date: m.date || m.created_at || 0 }))
  return JSON.stringify({ login: true, matches, why })
})())JS";

    const char *FACEIT_LINK_JS = R"JS((async () => {
  if (location.host !== 'www.faceit.com' || document.title === 'Just a moment...') return null
  const m = await (await fetch('/api/match/v2/match/%ID%', { credentials: 'include' })).json()
  const p = (m && (m.payload || m)) || {}
  const t = typeof p.finishedAt === 'number' ? p.finishedAt * (p.finishedAt < 1e12 ? 1000 : 1) : Date.parse(p.finishedAt || '') || 0
  const age = t ? Math.round((Date.now() - t) / 1000) : -1
  const res = (p.demoURLs || [])[0]
  const fin = String(p.finishedAt ?? '') + ' ' + Object.keys(p).filter(k => /finish|ended|end_?time/i.test(k)).join(',')
  return JSON.stringify({ resource: res || '', age, fin, why: res ? '' : 'no demo yet' })
})())JS";

    struct job_t
    {
        std::string id;
        std::string url;
        std::wstring name;
        bool bz2 = false;
        bool asked = false;
    };

    std::wstring g_dir;
    std::wstring g_done_path;
    std::set<std::string> g_done;
    std::set<std::string> g_queued;
    std::mutex g_mu;
    std::condition_variable g_cv;
    std::deque<job_t> g_jobs;
    std::thread g_worker;
    std::thread g_clock;
    bool g_stop = false;
    bool g_steam = false;
    bool g_faceit = false;
    bool g_checking = false;
    std::atomic<ULONGLONG> g_match_end{0};
    std::set<std::string> g_asked;
    std::set<std::string> g_ready;
    std::map<std::string, ULONGLONG> g_watch;
    std::map<std::string, ULONGLONG> g_waiting;
    std::map<std::string, int> g_tries;
    std::map<std::string, ULONGLONG> g_first;
    const DWORD WAIT_RETRY_MS = 4 * 1000;
    const ULONGLONG WATCH_WAIT_MS = 120 * 1000;
    const int WAIT_FOR_S = 15 * 60;

    bool take_asked(const std::string &id)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_asked.erase(id) > 0;
    }

    std::string folder()
    {
        return text::utf8(g_dir);
    }

    void load_done()
    {
        FILE *f = _wfopen(g_done_path.c_str(), L"rb");
        if (!f)
            return;
        char line[512];
        while (fgets(line, sizeof(line), f))
        {
            std::string s = line;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
                s.pop_back();
            if (!s.empty())
                g_done.insert(s);
        }
        fclose(f);
    }

    void mark_done(const std::string &id)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_done.insert(id).second)
            return;
        FILE *f = _wfopen(g_done_path.c_str(), L"ab");
        if (f)
        {
            fprintf(f, "%s\n", id.c_str());
            fclose(f);
        }
    }

    bool known(const std::string &id)
    {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_done.count(id) || g_queued.count(id) || g_ready.count(id);
    }

    void queue(job_t job)
    {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_done.count(job.id) || !g_queued.insert(job.id).second)
                return;
            ULONGLONG end = g_match_end;
            if (end)
                dbg::print("[downloads] queued %s, %llu s after the match ended", job.id.c_str(), (GetTickCount64() - end) / 1000);
            else
                dbg::print("[downloads] queued %s", job.id.c_str());
            g_jobs.push_back(std::move(job));
        }
        g_cv.notify_all();
    }

    bool download(const std::string &url, const std::wstring &path, uint64_t &size)
    {
        FILE *f = _wfopen(path.c_str(), L"wb");
        if (!f)
            return false;
        size = 0;
        bool ok = net::fetch(text::wide(url), [&](const char *d, size_t n)
                             {
            size += n;
            return fwrite(d, 1, n, f) == n; });
        ok = fclose(f) == 0 && ok && size >= 1024;
        return ok;
    }

    bool unpack(const std::wstring &from, const std::wstring &to, std::string &err)
    {
        HANDLE file = CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            err = "cant open download";
            return false;
        }
        LARGE_INTEGER len = {};
        GetFileSizeEx(file, &len);
        HANDLE map = len.QuadPart ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
        const uint8_t *src = map ? (const uint8_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
        FILE *out = src ? _wfopen(to.c_str(), L"wb") : nullptr;
        bool ok = out && bz2x::decompress(src, (size_t)len.QuadPart, [out](const char *d, size_t n)
                                          { return fwrite(d, 1, n, out) == n; }, err, 1);
        if (out && fclose(out) != 0)
            ok = false;
        if (src)
            UnmapViewOfFile(src);
        if (map)
            CloseHandle(map);
        CloseHandle(file);
        if (!src && err.empty())
            err = "cant map download";
        return ok;
    }

    void tell(const char *type, const std::string &id, const std::string &rest)
    {
        window::post_json(std::string("{\"type\":\"") + type + "\",\"id\":\"" + json::escape(id) + "\"" + rest + "}");
    }

    void run(const job_t &job)
    {
        bool asked = take_asked(job.id) || job.asked;
        auto t0 = GetTickCount64();
        std::wstring final_path = g_dir + L"\\" + job.name;
        std::wstring part = final_path + L".part";
        std::wstring packed = final_path + L".bz2.part";
        uint64_t size = 0;
        if (!download(job.url, job.bz2 ? packed : part, size))
        {
            DeleteFileW((job.bz2 ? packed : part).c_str());
            dbg::print("[downloads] %s: download failed (%llu bytes)", job.id.c_str(), size);
            tell("demo_failed", job.id, ",\"asked\":" + std::string(asked ? "true" : "false"));
            return;
        }
        auto t1 = GetTickCount64();
        std::string err;
        bool ok = true;
        if (job.bz2)
        {
            ok = unpack(packed, part, err);
            DeleteFileW(packed.c_str());
        }
        if (!ok || !MoveFileExW(part.c_str(), final_path.c_str(), MOVEFILE_REPLACE_EXISTING))
        {
            DeleteFileW(part.c_str());
            dbg::print("[downloads] %s: save failed %s", job.id.c_str(), err.c_str());
            tell("demo_failed", job.id, ",\"asked\":" + std::string(asked ? "true" : "false"));
            return;
        }
        mark_done(job.id);
        dbg::print("[downloads] %s: %llu bytes in %llu ms, unpacked in %llu ms", job.id.c_str(), size, t1 - t0, GetTickCount64() - t1);
        ULONGLONG end = g_match_end.exchange(0);
        if (end)
            dbg::print("[downloads] demo ready %llu s after the match ended", (GetTickCount64() - end) / 1000);
        window::post_rescan();
        tell("demo_ready", job.id, ",\"path\":\"" + json::escape(text::utf8(final_path)) + "\",\"asked\":" + (asked ? "true" : "false"));
    }

    void work()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        for (;;)
        {
            job_t job;
            {
                std::unique_lock<std::mutex> lock(g_mu);
                g_cv.wait(lock, []
                          { return g_stop || !g_jobs.empty(); });
                if (g_stop)
                    return;
                job = g_jobs.front();
                g_jobs.pop_front();
            }
            while (gsi::playing())
            {
                std::unique_lock<std::mutex> lock(g_mu);
                if (g_cv.wait_for(lock, std::chrono::seconds(10), []
                                  { return g_stop; }))
                    return;
            }
            run(job);
            std::lock_guard<std::mutex> lock(g_mu);
            g_queued.erase(job.id);
        }
    }

    int64_t gmt_seconds(const std::string &s)
    {
        int y, mo, d, h, mi, se;
        if (sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se) != 6)
            return 0;
        tm t = {};
        t.tm_year = y - 1900;
        t.tm_mon = mo - 1;
        t.tm_mday = d;
        t.tm_hour = h;
        t.tm_min = mi;
        t.tm_sec = se;
        return (int64_t)_mkgmtime(&t);
    }

    bool recent(int64_t when)
    {
        return when > 0 && (int64_t)time(nullptr) - when < (int64_t)MAX_AGE_DAYS * 86400;
    }

    std::string file_part(const std::string &url)
    {
        std::string s = url.substr(0, url.find('?'));
        size_t slash = s.rfind('/');
        return slash == std::string::npos ? s : s.substr(slash + 1);
    }

    bool safe_name(const std::string &s)
    {
        return !s.empty() && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") == std::string::npos && s.find("..") == std::string::npos;
    }

    void check_faceit_links(std::vector<std::string> ids)
    {
        if (ids.empty())
        {
            g_checking = false;
            return;
        }
        std::string id = ids.back();
        ids.pop_back();
        std::string js = FACEIT_LINK_JS;
        js.replace(js.find("%ID%"), 4, id);
        web::eval_page(FACEIT_URL, js, [id, ids](bool ok, const std::string &body)
                       {
            json_t r;
            std::string err;
            std::string res = ok && json::parse(body, r, err) ? json::str(json::at(r, "resource")) : "";
            if (res.empty()) {
                dbg::print("[downloads] faceit %s: %s", id.c_str(), ok ? json::str(json::at(r, "why")).c_str() : "no answer");
                return check_faceit_links(ids);
            }

            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_ready.insert("faceit:" + id);
            }
            dbg::print("[downloads] faceit %s: demo ready", id.c_str());
            g_checking = false;
            if (web::faceit_room(id, true)) {
                std::lock_guard<std::mutex> lock(g_mu);
                g_watch[id] = GetTickCount64() + WATCH_WAIT_MS;
            } });
    }

    void fetch_faceit(const std::string &raw)
    {
        std::string id = text::lower(raw);
        if (!safe_name(id))
            return;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_asked.insert("faceit:" + id);
            g_waiting.erase(id);
            g_first.emplace(id, GetTickCount64());
            if (g_queued.count("faceit:" + id))
                return;
            g_done.erase("faceit:" + id);
        }
        std::string js = FACEIT_LINK_JS;
        js.replace(js.find("%ID%"), 4, id);
        dbg::print("[downloads] faceit %s: asked from the match room", id.c_str());
        web::eval_page(FACEIT_URL, js, [id](bool ok, const std::string &body)
                       {
            json_t r;
            std::string err;
            std::string res = ok && json::parse(body, r, err) ? json::str(json::at(r, "resource")) : "";
            if (res.empty()) {
                std::lock_guard<std::mutex> lock(g_mu);
                // keep asking for a while after the click: FACEIT answers 403 until the demo is ready
                // only for a match that just ended: an old one (a meeting opened from the room) fails right away
                double age = json::num(json::at(r, "age"), -1);
                bool fresh = ok && age < 6 * 3600 && GetTickCount64() - g_first[id] < (ULONGLONG)WAIT_FOR_S * 1000;
                if (fresh) {
                    if (!g_tries[id]++)
                        dbg::print("[downloads] faceit %s: %s, trying every %lu s (age %d, finished %s)", id.c_str(), json::str(json::at(r, "why")).c_str(), WAIT_RETRY_MS / 1000,
                                   (int)json::num(json::at(r, "age"), -1), json::str(json::at(r, "fin")).c_str());
                    g_waiting[id] = GetTickCount64() + WAIT_RETRY_MS;
                    return;
                }
                dbg::print("[downloads] faceit %s: %s after %d tries", id.c_str(), ok ? json::str(json::at(r, "why")).c_str() : "no answer", g_tries[id] + 1);
                g_tries.erase(id);
                g_first.erase(id);
                g_asked.erase("faceit:" + id);
                tell("demo_failed", "faceit:" + id, ",\"asked\":true,\"why\":\"" + std::string(ok ? "nodemo" : "failed") + "\"");
                return;
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_waiting.erase(id);
                if (int n = g_tries[id])
                    dbg::print("[downloads] faceit %s: demo ready after %d tries", id.c_str(), n + 1);
                g_tries.erase(id);
                g_first.erase(id);
            }
            web::faceit_demo(id, [id](bool clicked)
                             {
                dbg::print("[downloads] faceit %s: watch demo %s", id.c_str(), clicked ? "clicked" : "button not found");
                if (clicked)
                    return;

                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    g_asked.erase("faceit:" + id);
                }
                tell("demo_failed", "faceit:" + id, ",\"asked\":true,\"why\":\"failed\""); }); });
    }

    bool page_demo(const std::string &url)
    {
        std::string name = file_part(url);
        std::string id = text::lower(name.substr(0, FACEIT_ID_LEN));
        bool demo = url.rfind("https://", 0) == 0 && name.size() > FACEIT_ID_LEN + strlen(DEMO_EXT) && name.compare(name.size() - strlen(DEMO_EXT), std::string::npos, DEMO_EXT) == 0;
        if (!demo || !safe_name(name) || !safe_name(id))
            return false;

        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_asked.insert("faceit:" + id);
            g_ready.erase("faceit:" + id);
            g_watch.erase(id);
        }
        queue({ "faceit:" + id, url, text::wide(name), false, true });
        return true;
    }

    void check_faceit()
    {
        std::string js = FACEIT_LIST_JS;
        js.replace(js.find("%SIZE%"), 6, std::to_string(FACEIT_LIST_SIZE));
        web::eval_page(FACEIT_URL, js, [](bool ok, const std::string &body)
                       {
            json_t r;
            std::string err;
            if (!ok || !json::parse(body, r, err)) {
                dbg::print("[downloads] faceit: no answer");
                g_checking = false;
                return;
            }
            const json_t* login = json::at(r, "login");
            if (!login || !login->b) {
                dbg::print("[downloads] faceit: not signed in");
                g_checking = false;
                return;
            }
            std::string why = json::str(json::at(r, "why"));
            if (!why.empty()) {
                dbg::print("[downloads] faceit: %s", why.c_str());
                g_checking = false;
                return;
            }
            std::vector<std::string> ids;
            const json_t* ms = json::at(r, "matches");
            for (size_t i = 0; ms && ms->kind == jk_arr && i < ms->arr.size(); i++) {
                std::string id = text::lower(json::str(json::at(ms->arr[i], "id")));
                int64_t when = (int64_t)(json::num(json::at(ms->arr[i], "date")) / 1000);
                if (safe_name(id) && recent(when) && !known("faceit:" + id) && (int)ids.size() < MAX_PER_CHECK)
                    ids.push_back(id);
            }
            dbg::print("[downloads] faceit: %zu new", ids.size());
            check_faceit_links(ids); });
    }

    void check_steam(bool then_faceit)
    {
        web::eval_page(GCPD_URL, GCPD_JS, [then_faceit](bool ok, const std::string &body)
                       {
            json_t r;
            std::string err;
            const json_t* login = ok && json::parse(body, r, err) ? json::at(r, "login") : nullptr;
            if (!login || !login->b) {
                dbg::print("[downloads] steam: %s", ok ? "not signed in" : "no answer");
            } else {
                int added = 0;
                const json_t* ms = json::at(r, "matches");
                for (size_t i = 0; ms && ms->kind == jk_arr && i < ms->arr.size(); i++) {
                    std::string url = json::str(json::at(ms->arr[i], "url"));
                    std::string name = file_part(url);
                    if (name.size() < 9 || name.compare(name.size() - 8, 8, ".dem.bz2") != 0 || !safe_name(name))
                        continue;
                    std::string base = name.substr(0, name.size() - 4);
                    if (!recent(gmt_seconds(json::str(json::at(ms->arr[i], "when")))) || known("steam:" + base) || added >= MAX_PER_CHECK)
                        continue;
                    if (url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0)
                        continue;
                    queue({"steam:" + base, url, text::wide("match730_" + base), true});
                    added++;
                }
                dbg::print("[downloads] steam: %d new", added);
            }
            if (then_faceit)
                check_faceit();
            else
                g_checking = false; });
    }

    void check()
    {
        if (g_checking || (!g_steam && !g_faceit) || gsi::playing())
            return;
        g_checking = true;
        if (g_steam)
            check_steam(g_faceit);
        else
            check_faceit();
    }

    void clock()
    {
        DWORD wait = FIRST_CHECK_MS;
        bool was_playing = false;
        bool asked_live = false;
        ULONGLONG next = GetTickCount64() + wait;
        for (;;)
        {
            {
                std::unique_lock<std::mutex> lock(g_mu);
                if (g_cv.wait_for(lock, std::chrono::seconds(1), []
                                  { return g_stop; }))
                    return;
            }
            bool playing = gsi::playing();
            ULONGLONG now = GetTickCount64();
            std::vector<std::string> due;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (auto &[id, at] : g_waiting)
                    if (now >= at) {
                        due.push_back(id);
                        at = now + 10 * 60 * 1000;
                    }
            }
            for (const std::string &id : due)
                window::on_ui([id]
                              { fetch_faceit(id); });
            std::vector<std::string> blocked;
            {
                std::lock_guard<std::mutex> lock(g_mu);
                for (auto it = g_watch.begin(); it != g_watch.end();)
                {
                    if (now < it->second)
                    {
                        ++it;
                        continue;
                    }

                    blocked.push_back(it->first);
                    it = g_watch.erase(it);
                }
            }
            for (const std::string &id : blocked)
            {
                dbg::print("[downloads] faceit %s: no download %llu s after watch demo, captcha or missing button", id.c_str(), WATCH_WAIT_MS / 1000);
                tell("demo_failed", "faceit:" + id, ",\"asked\":false,\"why\":\"blocked\"");
            }
            if (playing && !was_playing && g_faceit && gsi::demo_mode())
            {
                // the FACEIT tab may never have been opened: ask once in the background for the live match
                asked_live = true;
                window::on_ui([]
                              { web::faceit_live(); });
            }
            if (was_playing && !playing)
            {
                if (asked_live)
                    window::on_ui([]
                                  { web::faceit_live(); });
                asked_live = false;
                if (gsi::demo_mode())
                {
                    g_match_end = now;
                    next = now;
                    dbg::print("[downloads] match ended, checking for its demo");
                }
                else
                    dbg::print("[downloads] match ended, no demo to download for this mode");
            }
            if (playing != was_playing)
                window::post_json(std::string("{\"type\":\"in_match\",\"on\":") + (playing ? "true" : "false") + "}");
            was_playing = playing;
            ULONGLONG end = g_match_end;
            if (end && now - end > AFTER_MATCH_FOR_MS)
            {
                g_match_end = 0;
                end = 0;
                dbg::print("[downloads] no new demo within %llu min of the match", AFTER_MATCH_FOR_MS / 60000);
            }
            if (now >= next)
            {
                next = now + (end ? AFTER_MATCH_EVERY_MS : CHECK_EVERY_MS);
                window::on_ui([]
                              { check(); });
            }
        }
    }

    void set(bool steam, bool faceit)
    {
        bool more = (steam && !g_steam) || (faceit && !g_faceit);
        g_steam = steam;
        g_faceit = faceit;
        dbg::print("[downloads] steam %s, faceit %s", steam ? "on" : "off", faceit ? "on" : "off");
        if (more)
            check();
    }

    void init(const std::wstring &data_dir)
    {
        g_dir = data_dir + L"\\demos";
        CreateDirectoryW(g_dir.c_str(), nullptr);
        g_done_path = data_dir + L"\\downloads.txt";
        load_done();
        g_stop = false;
        g_worker = std::thread(work);
        g_clock = std::thread(clock);
    }

    void cleanup()
    {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_stop = true;
        }
        g_cv.notify_all();
        if (g_clock.joinable())
            g_clock.join();
        if (g_worker.joinable())
            g_worker.detach();
    }
}
