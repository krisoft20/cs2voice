#include "pch.h"

#include <chrono>

#include "demos/finder.h"
#include "game/weapons.h"
#include "geo/map.h"
#include "model/geom.h"
#include "model/match.h"
#include "model/vis.h"
#include "perf/input.h"
#include "perf/perf.h"

// prototype: cheat signals from one demo. prints numbers and moments, decides nothing

using clk = std::chrono::steady_clock;

static const double M_YAW = 0.022;
static const double BODY_HALF = 11.0;
static const double NEAR_DEG = 5.0;
static const double TRACK_MIN_S = 0.5;
static const double TRACK_DRIFT = 8.0;
static const double TRACK_MOVED = 100.0;
static const double SEEN_S = 5.0;
static const double SPOT_S = 3.0;
static const double HEARD_S = 3.0;
static const double STEP_RANGE = 1500.0;
static const double FIRE_RANGE = 4000.0;
static const double FLICK_MIN = 3.0;

enum info_t {
    in_seen = 1,
    in_spotted = 2,
    in_heard = 4,
};

struct aim_t {
    double off = 1e9;
    double radius = 0;
    double dist = 0;
    bool ok = false;
};

struct row_t {
    const char* kind = "";
    int tick = 0;
    int other = -1;
    double v[6] = {};
};

struct moment_t {
    int tick = 0;
    int other = -1;
    double score = 0;
    std::string text;
};

struct out_t {
    std::vector<row_t> rows;
    std::vector<moment_t> moments;
    std::map<std::string, double> stat;
};

static const match_t* g_m = nullptr;
static const map_geo_t* g_g = nullptr;
static const vis_t* g_v = nullptr;
static double g_dt = 1.0 / 64;
static std::vector<std::pair<int, int>> g_rounds;
static std::vector<std::vector<sound_t>> g_sounds;
static std::vector<std::vector<std::pair<int, uint32_t>>> g_fires;

static double ms(double ticks) {
    return ticks * g_dt * 1000.0;
}

static double quant(std::vector<double> v, double q) {
    if (v.empty())
        return -1;

    std::sort(v.begin(), v.end());
    double at = q * (double)(v.size() - 1);
    size_t lo = (size_t)at;
    if (lo + 1 >= v.size())
        return v.back();

    return v[lo] + (v[lo + 1] - v[lo]) * (at - (double)lo);
}

static int round_of(int tick, double& clock) {
    for (size_t i = 0; i < g_rounds.size(); i++) {
        if (tick >= g_rounds[i].first && tick <= g_rounds[i].second + 64 * 8) {
            clock = (tick - g_rounds[i].first) * g_dt;
            return (int)i + 1;
        }
    }

    clock = 0;
    return 0;
}

static bool pos_at(int slot, double t, vec3_t& feet, double& eye_z) {
    int k = (int)floor(t);
    const pstate_t* a = model::at(*g_m, slot, k);
    const pstate_t* b = model::at(*g_m, slot, k + 1);
    if (!a || !(a->flags & pf_alive))
        return false;

    if (!b || !(b->flags & pf_alive))
        b = a;

    double f = t - k;
    feet = { a->pos[0] + (b->pos[0] - a->pos[0]) * f, a->pos[1] + (b->pos[1] - a->pos[1]) * f, a->pos[2] + (b->pos[2] - a->pos[2]) * f };
    eye_z = a->eye_z > 0 ? a->eye_z : 64.0;
    return true;
}

// own eye at the player's time tp, enemy where the client drew him (render time tr)
static aim_t aim_at(int slot, int enemy, double tp, double tr, double pitch, double yaw) {
    aim_t out;
    vec3_t me, him;
    double my_z, his_z;
    if (!pos_at(slot, tp, me, my_z) || !pos_at(enemy, tr, him, his_z))
        return out;

    vec3_t eye = { me.x, me.y, me.z + my_z };
    vec3_t dir = geom::forward(pitch, yaw);
    for (int k = 0; k < 8; k++) {
        vec3_t p = { him.x, him.y, him.z + 8.0 + (his_z - 4.0) * k / 7.0 };
        out.off = std::min(out.off, geom::angle_between(dir, geom::sub(p, eye)));
    }

    out.dist = geom::len(geom::sub({ him.x, him.y, him.z + his_z - 18.0 }, eye));
    out.radius = atan2(BODY_HALF, std::max(1.0, out.dist)) * 180.0 / 3.14159265358979;
    out.ok = true;
    return out;
}

static bool drawn(int slot, int enemy, double tp, double tr) {
    vec3_t me, him;
    double my_z, his_z;
    if (!pos_at(slot, tp, me, my_z) || !pos_at(enemy, tr, him, his_z))
        return false;

    fvec_t eye = { (float)me.x, (float)me.y, (float)(me.z + my_z) };
    fvec_t feet = { (float)him.x, (float)him.y, (float)him.z };
    if (!geo::body_visible(*g_g, eye, feet, (float)his_z))
        return false;

    return !vis::smoked(*g_m, (int)floor(tr), eye, { feet.x, feet.y, feet.z + (float)his_z - 18.f });
}

static bool foes(int a, int b, int tick) {
    const pstate_t* sa = model::at(*g_m, a, tick);
    const pstate_t* sb = model::at(*g_m, b, tick);
    return sa && sb && (sa->flags & sb->flags & pf_alive) && sa->team >= 2 && sb->team >= 2 && sa->team != sb->team;
}

static int info_at(int slot, int enemy, int tick, double* unseen_s = nullptr) {
    const match_t& m = *g_m;
    int mask = 0;
    int seen_back = (int)(SEEN_S / g_dt), spot_back = (int)(SPOT_S / g_dt), heard_back = (int)(HEARD_S / g_dt);
    if (unseen_s)
        *unseen_s = 60.0;

    for (int t = tick; t >= 0 && t >= tick - (unseen_s ? (int)(60.0 / g_dt) : seen_back); t -= g_v->stride) {
        if (!((vis::seen(*g_v, t, slot) >> enemy) & 1))
            continue;

        if (tick - t <= seen_back)
            mask |= in_seen;

        if (unseen_s)
            *unseen_s = (tick - t) * g_dt;

        break;
    }

    const pstate_t* me = model::at(m, slot, tick);
    for (int t = tick; me && t >= 0 && t >= tick - spot_back && !(mask & in_spotted); t -= 4) {
        const pstate_t* se = model::at(m, enemy, t);
        if (!se)
            continue;

        for (const player_t& mate : m.players) {
            const pstate_t* sm = mate.slot >= 0 ? model::at(m, mate.slot, t) : nullptr;
            if (sm && sm->team == me->team && ((se->spotted[mate.slot >> 5] >> (mate.slot & 31)) & 1))
                mask |= in_spotted;
        }
    }

    const std::vector<sound_t>& snd = g_sounds[enemy];
    auto it = std::lower_bound(snd.begin(), snd.end(), tick - heard_back, [](const sound_t& s, int t) { return s.tick < t; });
    for (; it != snd.end() && it->tick <= tick && !(mask & in_heard); ++it) {
        const pstate_t* a = model::at(m, slot, it->tick);
        const pstate_t* b = model::at(m, enemy, it->tick);
        if (!a || !b)
            continue;

        double d = std::hypot(std::hypot(a->pos[0] - b->pos[0], a->pos[1] - b->pos[1]), a->pos[2] - b->pos[2]);
        if (d <= (it->kind == sk_fire ? FIRE_RANGE : STEP_RANGE))
            mask |= in_heard;
    }

    return mask;
}

static std::string info_text(int mask) {
    if (!mask)
        return "no sight, no sound, not on radar";

    std::string s;
    if (mask & in_seen)
        s += "seen<5s ";
    if (mask & in_spotted)
        s += "radar<3s ";
    if (mask & in_heard)
        s += "heard<3s ";

    s.pop_back();
    return s;
}

static uint32_t item_at(int slot, int tick) {
    const std::vector<std::pair<int, uint32_t>>& f = g_fires[slot];
    auto it = std::lower_bound(f.begin(), f.end(), std::make_pair(tick - 1, 0u));
    if (it == f.end() || it->first > tick + 3)
        return 0;

    return it->second;
}

static const char* name_of(int slot) {
    return slot >= 0 && slot < (int)g_m->players.size() ? g_m->players[slot].name.c_str() : "?";
}

// time from "enemy is drawn under the crosshair" to the click, per fresh click that was on a body
static void trigger(int slot, out_t& out) {
    const match_t& m = *g_m;
    const player_t& pl = m.players[slot];
    std::vector<double> dwell, still;
    int clicks = 0, on = 0, fast_still = 0, n_still = 0;
    for (const click_t& c : pl.clicks) {
        int tick = (int)floor(c.tp);
        const pstate_t* s = model::at(m, slot, tick);
        uint32_t item = item_at(slot, tick);
        if (!s || !(s->flags & pf_alive) || !(s->flags & pf_live) || !item || tick >= (int)m.live.size() || !m.live[tick])
            continue;

        clicks++;
        double lag = c.tp - c.tr;
        int best = -1;
        aim_t hit;
        for (const player_t& en : m.players) {
            if (en.slot < 0 || en.slot == slot || !foes(slot, en.slot, tick))
                continue;

            aim_t a = aim_at(slot, en.slot, c.tp, c.tr, c.pitch, c.yaw);
            if (a.ok && a.off <= a.radius && (best < 0 || a.off < hit.off) && drawn(slot, en.slot, c.tp, c.tr)) {
                best = en.slot;
                hit = a;
            }
        }

        if (best < 0)
            continue;

        on++;
        auto first = std::upper_bound(pl.views.begin(), pl.views.end(), c.tp, [](double t, const view_t& v) { return t < v.tp; });
        double entry = c.tp;
        size_t i = first - pl.views.begin();
        while (i > 0 && pl.views[i - 1].tp >= c.tp - 64) {
            const view_t& v = pl.views[i - 1];
            aim_t a = aim_at(slot, best, v.tp, v.tr, v.pitch, v.yaw);
            if (!a.ok || a.off > a.radius)
                break;

            entry = v.tp;
            i--;
        }

        double before = i > 0 ? pl.views[i - 1].tp : entry - 1;
        int back = 1;
        while (back <= 64 && drawn(slot, best, c.tp - back, c.tr - back))
            back++;

        // the truth sits between two samples; take the earlier one so a fast time is never my rounding
        double onset = c.tp - back;
        double from = std::max(before, onset);
        double d = ms(c.tp - from);
        double turned = 0;
        for (size_t k = std::min(i, pl.views.size() - 1); k > 0 && pl.views[k - 1].tp >= from - 6.4; k--) {
            const view_t& a = pl.views[k - 1];
            const view_t& b = pl.views[k];
            if (b.tp > from)
                continue;

            turned += geom::angle_between(geom::forward(a.pitch, a.yaw), geom::forward(b.pitch, b.yaw));
        }

        bool damage = false, head = false;
        for (const hurt_t& h : m.hurts) {
            if (h.attacker == slot && h.victim == best && h.tick >= tick - 1 && h.tick <= tick + 3) {
                damage = true;
                head |= h.hitgroup == 1;
            }
        }

        bool is_still = turned < 0.5;
        dwell.push_back(d);
        if (is_still) {
            n_still++;
            still.push_back(d);
            fast_still += d < 100.0;
        }

        row_t r = { "trigger", tick, best, { d, ms(c.tp - onset), turned, hit.dist, (double)item, (double)(damage + head) } };
        out.rows.push_back(r);
        // 60 players say humans do this all the time (0 to 8 per match), so not a moment unless asked
        if (is_still && d < 100.0 && getenv("CHEAT_ALL")) {
            char buf[256];
            snprintf(buf, sizeof(buf), "click %.0f ms after %s came under a still crosshair (drawn for %.0f ms, %.0f units, lag %.0f ms)%s", d, name_of(best), ms(c.tp - onset), hit.dist, ms(lag), head ? ", headshot" : damage ? ", hit" : ", miss");
            out.moments.push_back({ tick, best, 200.0 - d, buf });
        }
    }

    out.stat["clicks"] = clicks;
    out.stat["clicks_on"] = on;
    out.stat["dwell_p10"] = quant(dwell, 0.1);
    out.stat["dwell_med"] = quant(dwell, 0.5);
    out.stat["dwell_p90"] = quant(dwell, 0.9);
    out.stat["still_n"] = n_still;
    out.stat["still_med"] = quant(still, 0.5);
    out.stat["still_fast"] = fast_still;
}

struct path_t {
    double tp;
    double off;
    double radius;
    vec3_t dir;
    float pitch;
    float yaw;
};

static bool on_grid(double d, double q, float a, float b) {
    double ulp = std::max((double)nextafterf(fabsf(a), INFINITY) - fabsf(a), (double)nextafterf(fabsf(b), INFINITY) - fabsf(b));
    double k = std::round(fabs(d) / q);
    return fabs(fabs(d) - k * q) <= (1.5 + 0.5 * k) * ulp + k * q * 1e-6;
}

// the turn onto a target before the first hit on him: how big, how long, where it ended
static void flicks(int slot, double grid, out_t& out) {
    const match_t& m = *g_m;
    const player_t& pl = m.players[slot];
    std::map<int, int> last;
    std::vector<double> durs, speeds;
    int n = 0, snaps = 0, blind = 0;
    for (const hurt_t& h : m.hurts) {
        if (h.attacker != slot || h.tick >= (int)m.live.size() || !m.live[h.tick] || !perf::gun(h.weapon) || !foes(slot, h.victim, h.tick - 1))
            continue;

        auto seen = last.find(h.victim);
        bool fresh = seen == last.end() || h.tick - seen->second > (int)(2.0 / g_dt);
        last[h.victim] = h.tick;
        if (!fresh)
            continue;

        auto ck = std::upper_bound(pl.clicks.begin(), pl.clicks.end(), (double)h.tick + 1.0, [](double t, const click_t& c) { return t < c.tp; });
        if (ck == pl.clicks.begin() || (ck - 1)->tp < h.tick - 16.0)
            continue;

        const click_t& c = *(ck - 1);
        std::vector<path_t> p;
        auto v0 = std::lower_bound(pl.views.begin(), pl.views.end(), c.tp - 24.0, [](const view_t& v, double t) { return v.tp < t; });
        for (auto v = v0; v != pl.views.end() && v->tp < c.tp; ++v) {
            aim_t a = aim_at(slot, h.victim, v->tp, v->tr, v->pitch, v->yaw);
            if (a.ok)
                p.push_back({ v->tp, a.off, a.radius, geom::forward(v->pitch, v->yaw), v->pitch, v->yaw });
        }

        aim_t at_click = aim_at(slot, h.victim, c.tp, c.tr, c.pitch, c.yaw);
        if (!at_click.ok || p.size() < 4)
            continue;

        p.push_back({ c.tp, at_click.off, at_click.radius, geom::forward(c.pitch, c.yaw), c.pitch, c.yaw });
        size_t peak = 0;
        for (size_t i = 0; i < p.size(); i++)
            if (p[i].off > p[peak].off)
                peak = i;

        double end = p.back().off, size = p[peak].off - end;
        if (size < FLICK_MIN)
            continue;

        size_t start = peak, land = p.size() - 1;
        for (size_t i = peak; i < p.size(); i++)
            if (p[i].off >= end + 0.9 * size)
                start = i;

        for (size_t i = start; i < p.size(); i++) {
            if (p[i].off <= end + 0.1 * size) {
                land = i;
                break;
            }
        }

        double dur = ms(p[land].tp - p[start].tp);
        double speed = dur > 0 ? 0.8 * size / dur * 1000.0 : 0;
        double after = 0;
        for (size_t i = land + 1; i < p.size(); i++)
            after += geom::angle_between(p[i - 1].dir, p[i].dir);

        bool off_grid = false;
        const pstate_t* s = model::at(m, slot, (int)floor(p[start].tp));
        bool zoom = !s || (s->flags & (pf_scoped | pf_zoomed));
        for (size_t i = start + 1; i <= land && grid > 0 && !zoom; i++) {
            double dy = geom::wrap_deg((double)p[i].yaw - p[i - 1].yaw), dp = (double)p[i].pitch - p[i - 1].pitch;
            off_grid |= (dy != 0 && !on_grid(dy, grid, p[i].yaw, p[i - 1].yaw)) || (dp != 0 && !on_grid(dp, grid, p[i].pitch, p[i - 1].pitch));
        }

        double lag = c.tp - c.tr;
        bool saw = drawn(slot, h.victim, p[start].tp, p[start].tp - lag);
        bool snap = land - start <= 2 && dur <= 2.0 * ms(1) && p[land].off <= p[land].radius + 0.3;
        n++;
        durs.push_back(dur);
        speeds.push_back(speed);
        snaps += snap;
        blind += !saw;
        row_t r = { "flick", h.tick, h.victim, { size, dur, p[land].off, ms(c.tp - p[land].tp), after, (double)(land - start) + (off_grid ? 100 : 0) + (saw ? 0 : 1000) } };
        out.rows.push_back(r);
        if (snap || off_grid || (!saw && getenv("CHEAT_ALL"))) {
            char buf[320];
            snprintf(buf, sizeof(buf), "%.1f deg turn onto %s in %.0f ms (%d view samples), ended %.2f deg from the body, shot %.0f ms later%s%s%s", size, name_of(h.victim), dur, (int)(land - start), p[land].off, ms(c.tp - p[land].tp),
                     saw ? "" : ", target not drawn when the turn began", off_grid ? ", step off the mouse grid" : "", h.hitgroup == 1 ? ", headshot" : "");
            out.moments.push_back({ h.tick, h.victim, (snap ? 100.0 + size : 0) + (!saw ? 50.0 + size : 0) + (off_grid ? 80.0 : 0), buf });
        }
    }

    out.stat["flicks"] = n;
    out.stat["flick_med_ms"] = quant(durs, 0.5);
    out.stat["flick_p10_ms"] = quant(durs, 0.1);
    out.stat["flick_speed_p90"] = quant(speeds, 0.9);
    out.stat["flick_snaps"] = snaps;
    out.stat["flick_blind"] = blind;
}

// view steps that are not a whole number of mouse counts
static void grid(int slot, double q, out_t& out) {
    const match_t& m = *g_m;
    const std::vector<view_t>& views = m.players[slot].views;
    long long steps = 0, off = 0, big = 0;
    for (size_t i = 1; i < views.size() && q > 0; i++) {
        const view_t& a = views[i - 1];
        const view_t& b = views[i];
        if (b.tp - a.tp > 1.0 || b.tp <= a.tp)
            continue;

        // a stray all-zero history entry shows up now and then, 111 deg "flick" and back in 5 ms xd
        bool bad = (a.pitch == 0.f && a.yaw == 0.f) || (b.pitch == 0.f && b.yaw == 0.f);
        for (int t = (int)floor(a.tp) - 1; t <= (int)floor(b.tp) + 1 && !bad; t++) {
            const pstate_t* s = model::at(m, slot, t);
            bad = !s || !(s->flags & pf_alive) || !(s->flags & pf_live) || (s->flags & (pf_scoped | pf_zoomed));
        }

        double d = geom::wrap_deg((double)b.yaw - a.yaw);
        if (bad || d == 0.0 || fabs(a.pitch) > 88.f || fabs(b.pitch) > 88.f)
            continue;

        steps++;
        if (on_grid(d, q, a.yaw, b.yaw))
            continue;

        off++;
        if (fabs(d) < 1.0)
            continue;

        big++;
        row_t r = { "offgrid", (int)floor(b.tp), -1, { d, fabs(d) / q, ms(b.tp - a.tp), 0, 0, 0 } };
        out.rows.push_back(r);
    }

    out.stat["grid_steps"] = (double)steps;
    out.stat["grid_off"] = steps ? (double)off / steps : -1;
    out.stat["grid_big"] = (double)big;
}

struct run_t {
    int start = 0;
    int end = 0;
    vec3_t anchor;
    vec3_t from;
    double drift = 0;
    double moved = 0;
    double sum = 0;
    double dist = 0;
    int n = 0;
};

// crosshair stays on an enemy nobody can see while he moves, and leaves the spot where he was
static void track(int slot, out_t& out) {
    const match_t& m = *g_m;
    double total = 0, total_info = 0, alive_s = 0;
    int runs = 0;
    for (auto [s, e] : g_rounds)
        for (int t = s; t <= e; t += 2) {
            const pstate_t* sp = model::at(m, slot, t);
            alive_s += sp && (sp->flags & pf_alive) ? 2 * g_dt : 0;
        }

    for (const player_t& en : m.players) {
        if (en.slot < 0 || en.slot == slot)
            continue;

        for (auto [s, e] : g_rounds) {
            run_t r;
            bool open = false;
            for (int t = s; t <= e + 2; t += 2) {
                bool near = false;
                vec3_t eye, chest, dir;
                if (t <= e && foes(slot, en.slot, t) && !((vis::seen(*g_v, t, slot) >> en.slot) & 1)) {
                    const pstate_t* sp = model::at(m, slot, t);
                    const pstate_t* se = model::at(m, en.slot, t);
                    float pitch, yaw;
                    model::view_at(m, slot, t, pitch, yaw);
                    eye = { sp->pos[0], sp->pos[1], sp->pos[2] + (sp->eye_z > 0 ? sp->eye_z : 64.0) };
                    chest = { se->pos[0], se->pos[1], se->pos[2] + (se->eye_z > 0 ? se->eye_z : 64.0) - 18.0 };
                    dir = geom::forward(pitch, yaw);
                    double off = geom::angle_between(dir, geom::sub(chest, eye));
                    near = off < NEAR_DEG;
                    if (near && !open) {
                        open = true;
                        r = run_t{};
                        r.start = t;
                        r.anchor = chest;
                        r.from = chest;
                    }

                    if (near) {
                        r.end = t;
                        r.drift = std::max(r.drift, geom::angle_between(dir, geom::sub(r.anchor, eye)));
                        r.moved = std::max(r.moved, geom::len(geom::sub(chest, r.from)));
                        r.sum += off;
                        r.dist = geom::len(geom::sub(chest, eye));
                        r.n++;
                    }
                }

                if (near || !open)
                    continue;

                open = false;
                double dur = (r.end - r.start) * g_dt;
                if (dur < TRACK_MIN_S || r.drift < TRACK_DRIFT || r.moved < TRACK_MOVED)
                    continue;

                int mask = 0;
                for (int k = r.start; k <= r.end; k += 8)
                    mask |= info_at(slot, en.slot, k);

                row_t row = { "track", r.start, en.slot, { dur, r.drift, r.sum / r.n, r.dist, r.moved, (double)mask } };
                out.rows.push_back(row);
                total_info += mask ? dur : 0;
                if (mask)
                    continue;

                total += dur;
                runs++;
                if (!getenv("CHEAT_ALL"))
                    continue;

                char buf[256];
                snprintf(buf, sizeof(buf), "crosshair within %.1f deg of %s behind cover for %.1f s while he moved %.0f units (%.0f deg off where he started, %.0f units away); %s", r.sum / r.n, name_of(en.slot), dur, r.moved, r.drift, r.dist, info_text(mask).c_str());
                out.moments.push_back({ r.start, en.slot, 60.0 + dur * r.drift, buf });
            }
        }
    }

    out.stat["alive_s"] = alive_s;
    out.stat["track_n"] = runs;
    out.stat["track_s"] = total;
    out.stat["track_info_s"] = total_info;
    out.stat["track_per_10min"] = alive_s > 0 ? total / alive_s * 600.0 : 0;
}

static double bearing(int slot, int enemy, int t, int lag) {
    const pstate_t* me = model::at(*g_m, slot, t);
    const pstate_t* him = model::at(*g_m, enemy, t - lag);
    if (!me || !him)
        return 0;

    return atan2(him->pos[1] - me->pos[1], him->pos[0] - me->pos[0]) * 180.0 / 3.14159265358979;
}

// a tracked enemy turns around on screen: time until the view stops going the old way
static void reversals(int slot, out_t& out) {
    const match_t& m = *g_m;
    const player_t& pl = m.players[slot];
    std::vector<double> lags, delays;
    for (const click_t& c : pl.clicks)
        lags.push_back(c.tp - c.tr);

    const int lag = (int)std::lround(std::max(0.0, quant(lags, 0.5))), W = 4;
    for (const player_t& en : m.players) {
        if (en.slot < 0 || en.slot == slot || pl.views.empty())
            continue;

        for (auto [s, e] : g_rounds) {
            int skip = 0;
            for (int t = s + W + lag + 1; t + 40 <= e; t++) {
                if (t < skip || !((vis::seen(*g_v, t, slot) >> en.slot) & 1) || !foes(slot, en.slot, t + W) || !foes(slot, en.slot, t - W - lag) || !foes(slot, en.slot, t - lag))
                    continue;

                double b0 = bearing(slot, en.slot, t - W, lag), b1 = bearing(slot, en.slot, t, lag), b2 = bearing(slot, en.slot, t + W, lag);
                double before = geom::wrap_deg(b1 - b0), after = geom::wrap_deg(b2 - b1);
                if (before * after >= 0 || fabs(before) < 0.6 || fabs(after) < 0.6)
                    continue;

                float p0, y0, p1, y1;
                if (!model::view_at(m, slot, t - W, p0, y0) || !model::view_at(m, slot, t, p1, y1))
                    continue;

                double turned = geom::wrap_deg((double)y1 - y0);
                aim_t a = aim_at(slot, en.slot, t, t - lag, p1, y1);
                if (turned * before <= 0 || fabs(turned) < 0.5 * fabs(before) || !a.ok || a.off > 4.0)
                    continue;

                // one mouse count of jitter is not a turn; 0.2 deg back the other way is
                double dir = before > 0 ? 1.0 : -1.0, top = -1e9, top_at = t, found = -1;
                auto v = std::lower_bound(pl.views.begin(), pl.views.end(), (double)t - 2.0, [](const view_t& x, double tp) { return x.tp < tp; });
                double base = v != pl.views.end() ? v->yaw : 0;
                for (; v != pl.views.end() && v->tp <= t + 32.0 && found < 0; ++v) {
                    double y = geom::wrap_deg((double)v->yaw - base) * dir;
                    if (y > top) {
                        top = y;
                        top_at = v->tp;
                    }

                    if (top - y >= 0.2)
                        found = top_at;
                }

                skip = t + 24;
                if (found < 0)
                    continue;

                delays.push_back(ms(found - t));
                out.rows.push_back({ "reversal", t, en.slot, { ms(found - t), before, after, a.off, a.dist, 0 } });
            }
        }
    }

    out.stat["rev_n"] = (double)delays.size();
    out.stat["rev_med"] = quant(delays, 0.5);
    out.stat["rev_p25"] = quant(delays, 0.25);
    out.stat["rev_p75"] = quant(delays, 0.75);
}

// what the demo playback shows, tick by tick: a step that lands straight on an enemy, seen or hidden, and a view that zigzags
static void jumps(int slot, out_t& out) {
    const match_t& m = *g_m;
    int big = 0, on_seen = 0, on_hidden = 0, zig = 0;
    double alive = 0;
    for (auto [s, e] : g_rounds) {
        double d1 = 0, d2 = 0;
        for (int t = s + 1; t <= e; t++) {
            const pstate_t* a = model::at(m, slot, t - 1);
            const pstate_t* b = model::at(m, slot, t);
            if (!a || !b || !(a->flags & b->flags & pf_alive)) {
                d1 = d2 = 0;
                continue;
            }

            double dy = geom::wrap_deg((double)b->yaw - a->yaw);
            alive += g_dt;
            zig += (d2 > 0.5 && d1 < -0.5 && dy > 0.5) || (d2 < -0.5 && d1 > 0.5 && dy < -0.5);
            d2 = d1;
            d1 = dy;
            vec3_t da = geom::forward(a->pitch, a->yaw), db = geom::forward(b->pitch, b->yaw);
            double step = geom::angle_between(da, db);
            if (step < 3.0)
                continue;

            big++;
            vec3_t eye = { b->pos[0], b->pos[1], b->pos[2] + (b->eye_z > 0 ? b->eye_z : 64.0) };
            for (const player_t& en : m.players) {
                if (en.slot < 0 || en.slot == slot || !foes(slot, en.slot, t))
                    continue;

                const pstate_t* se = model::at(m, en.slot, t);
                double z = se->eye_z > 0 ? se->eye_z : 64.0;
                vec3_t head = geom::sub({ se->pos[0], se->pos[1], se->pos[2] + z }, eye), chest = geom::sub({ se->pos[0], se->pos[1], se->pos[2] + z - 18.0 }, eye);
                double before = std::min(geom::angle_between(da, head), geom::angle_between(da, chest)), after = std::min(geom::angle_between(db, head), geom::angle_between(db, chest));
                double radius = atan2(BODY_HALF, std::max(1.0, geom::len(chest))) * 180.0 / 3.14159265358979;
                if (after > std::max(0.8, radius) || before < 4.0 * after || before - after < 0.7 * step)
                    continue;

                bool seen = vis::visible(m, *g_g, t, slot, en.slot);
                on_seen += seen;
                on_hidden += !seen;
                out.rows.push_back({ "jump", t, en.slot, { step, before, after, geom::len(chest), (double)seen, 0 } });
                char buf[256];
                snprintf(buf, sizeof(buf), "view moved %.1f deg in one tick onto %s (%s), from %.1f to %.2f deg off him, %.0f units", step, name_of(en.slot), seen ? "in sight" : "behind cover", before, after, geom::len(chest));
                out.moments.push_back({ t, en.slot, (seen ? 250.0 : 320.0) + step, buf });
                break;
            }
        }
    }

    out.stat["jump_big"] = big;
    out.stat["jump_seen"] = on_seen;
    out.stat["jump_hidden"] = on_hidden;
    out.stat["zig"] = zig;
    out.stat["zig_per_min"] = alive > 0 ? zig / alive * 60.0 : 0;
}

static void kills(int slot, const perf_t& pf, out_t& out) {
    const match_t& m = *g_m;
    int cover = 0, cover_blind = 0;
    for (const death_t& d : m.deaths) {
        if (d.tick < m.match_start || d.attacker != slot || d.victim == slot || d.victim < 0 || !foes(slot, d.victim, d.tick - 1) || (!d.smoke && d.penetrated <= 0))
            continue;

        double unseen = 0;
        int mask = info_at(slot, d.victim, d.tick - 2, &unseen);
        cover++;
        cover_blind += !mask;
        row_t r = { "coverkill", d.tick, d.victim, { unseen, (double)mask, (double)d.penetrated, (double)d.smoke, (double)d.headshot, 0 } };
        out.rows.push_back(r);
        if (mask)
            continue;

        char buf[256];
        snprintf(buf, sizeof(buf), "kill on %s %s%s, last seen %.0f s before; %s", name_of(d.victim), d.penetrated > 0 ? "through a wall" : "through smoke", d.headshot ? " (headshot)" : "", unseen, info_text(mask).c_str());
        out.moments.push_back({ d.tick, d.victim, 150.0, buf });
    }

    std::vector<double> cold;
    for (const perf_sample_t& s : pf.placement_at) {
        int mask = info_at(slot, s.other, s.tick - 2) & ~in_seen;
        const pstate_t* me = model::at(m, slot, s.tick);
        const pstate_t* him = model::at(m, s.other, s.tick);
        float hp = 0, hy = 0;
        double facing = -1, range = 0;
        if (me && him && model::view_at(m, s.other, s.tick, hp, hy)) {
            vec3_t to_me = { me->pos[0] - him->pos[0], me->pos[1] - him->pos[1], me->pos[2] - him->pos[2] };
            facing = geom::angle_between(geom::forward(hp, hy), to_me);
            range = geom::len(to_me);
        }

        row_t r = { "placement", s.tick, s.other, { s.value, (double)mask, facing, range, 0, 0 } };
        out.rows.push_back(r);
        if (!mask)
            cold.push_back(s.value);
    }

    for (const perf_sample_t& s : pf.reaction_at)
        out.rows.push_back({ "reaction", s.tick, s.other, { s.value, (double)(info_at(slot, s.other, s.tick - 2) & ~in_seen), 0, 0, 0, 0 } });

    // first hit on an enemy: how fast, how far off the crosshair was when he appeared, and how much of that
    // came from turning in the half second before he could be seen
    std::vector<double> gains;
    int fast = 0, fast_cold = 0, pre = 0;
    for (const perf_sample_t& s : pf.ttd_at) {
        int on = s.tick - (int)std::lround(s.value / 1000.0 / g_dt), back = (int)(0.5 / g_dt);
        const pstate_t* me = model::at(m, slot, on);
        const pstate_t* him = model::at(m, s.other, on);
        float p0, y0, p1, y1;
        if (!me || !him || !model::view_at(m, slot, on, p1, y1) || !model::view_at(m, slot, on - back, p0, y0))
            continue;

        vec3_t eye = { me->pos[0], me->pos[1], me->pos[2] + (me->eye_z > 0 ? me->eye_z : 64.0) };
        vec3_t to = geom::sub({ him->pos[0], him->pos[1], him->pos[2] + (him->eye_z > 0 ? him->eye_z : 64.0) - 18.0 }, eye);
        double off = geom::angle_between(geom::forward(p1, y1), to), gain = geom::angle_between(geom::forward(p0, y0), to) - off;
        int mask = info_at(slot, s.other, on - 2);
        bool head = false;
        for (const hurt_t& h : m.hurts)
            head |= h.attacker == slot && h.victim == s.other && h.tick == s.tick && h.hitgroup == 1;

        gains.push_back(gain);
        fast += s.value < 250.0;
        fast_cold += s.value < 250.0 && !mask;
        pre += gain >= 3.0 && off <= 3.0 && !mask;
        out.rows.push_back({ "ttd", s.tick, s.other, { s.value, off, gain, (double)mask, geom::len(to), (double)head } });
        if (s.value >= 250.0)
            continue;

        char buf[320];
        snprintf(buf, sizeof(buf), "first hit on %s %.0f ms after he came into view%s, %.0f units; crosshair was %.1f deg off him at that moment, %+.1f deg from turning in the half second before; %s", name_of(s.other), s.value, head ? " (head)" : "",
                 geom::len(to), off, gain, info_text(mask).c_str());
        out.moments.push_back({ s.tick, s.other, 400.0 - s.value + (mask ? 0 : 60.0) + std::min(40.0, std::max(0.0, gain) * 4.0), buf });
    }

    out.stat["fast_hits"] = fast;
    out.stat["fast_cold"] = fast_cold;
    out.stat["hits_n"] = (double)pf.ttd_at.size();
    out.stat["pre_gain_med"] = quant(gains, 0.5);
    out.stat["pre_turns"] = pre;
    out.stat["cover_kills"] = cover;
    out.stat["cover_blind"] = cover_blind;
    out.stat["cold_n"] = (double)cold.size();
    out.stat["cold_placement"] = quant(cold, 0.5);
    out.stat["cold_under2"] = (double)std::count_if(cold.begin(), cold.end(), [](double x) { return x < 2.0; });
}

static void dump(int slot, int tick, int before, int after) {
    const match_t& m = *g_m;
    const player_t& pl = m.players[slot];
    double q = input::sens(m, slot) * M_YAW;
    const view_t* prev = nullptr;
    for (const view_t& v : pl.views) {
        if (v.tp < tick - before || v.tp > tick + after) {
            prev = &v;
            continue;
        }

        double dy = prev ? geom::wrap_deg((double)v.yaw - prev->yaw) : 0, dp = prev ? (double)v.pitch - prev->pitch : 0;
        printf("  view tp %10.3f tr %10.3f  pitch %8.3f yaw %9.3f  step %8.3f %8.3f  counts %8.2f %8.2f", v.tp, v.tr, v.pitch, v.yaw, dp, dy, q > 0 ? dp / q : 0, q > 0 ? dy / q : 0);
        for (const player_t& en : m.players) {
            if (en.slot < 0 || en.slot == slot || !foes(slot, en.slot, (int)floor(v.tp)))
                continue;

            aim_t a = aim_at(slot, en.slot, v.tp, v.tr, v.pitch, v.yaw);
            if (a.ok && a.off < 30.0)
                printf("  %s %.2f/%.2f%s", en.name.c_str(), a.off, a.radius, drawn(slot, en.slot, v.tp, v.tr) ? " drawn" : "");
        }

        printf("\n");
        prev = &v;
    }

    for (const click_t& c : pl.clicks)
        if (c.tp >= tick - before && c.tp <= tick + after)
            printf("  click tp %.3f tr %.3f pitch %.3f yaw %.3f\n", c.tp, c.tr, c.pitch, c.yaw);

    for (const fire_t& f : m.fires)
        if (f.slot == slot && f.tick >= tick - before && f.tick <= tick + after)
            printf("  fire tick %d item %u pitch %.3f yaw %.3f recoil %.1f\n", f.tick, f.item, f.pitch, f.yaw, f.recoil);

    for (const hurt_t& h : m.hurts)
        if (h.attacker == slot && h.tick >= tick - before && h.tick <= tick + after)
            printf("  hurt tick %d %s dmg %d hitgroup %d %s\n", h.tick, name_of(h.victim), h.damage, h.hitgroup, h.weapon.c_str());

    for (const death_t& d : m.deaths)
        if ((d.attacker == slot || d.victim == slot) && d.tick >= tick - before && d.tick <= tick + after)
            printf("  death tick %d %s -> %s %s hs %d pen %d smoke %d\n", d.tick, name_of(d.attacker), name_of(d.victim), d.weapon.c_str(), d.headshot, d.penetrated, d.smoke);

    for (int t = tick - before; t <= tick + after; t += 4) {
        const pstate_t* s = model::at(m, slot, t);
        if (s)
            printf("  state tick %d pos %.0f %.0f %.0f pitch %.3f yaw %.3f flags %02x hp %d\n", t, s->pos[0], s->pos[1], s->pos[2], s->pitch, s->yaw, s->flags, s->health);
    }
}

int cheat_bench(int argc, char** argv) {
    if (argc < 3) {
        printf("usage: bench cheat <demo> [player name or steamid] [--out prefix] [--top n]\n");
        return 2;
    }

    std::string want, prefix;
    int top = 12;
    int dump_tick = -1, dump_before = 32, dump_after = 8;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc)
            prefix = argv[++i];
        else if (!strcmp(argv[i], "--top") && i + 1 < argc)
            top = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc)
            dump_tick = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--before") && i + 1 < argc)
            dump_before = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--after") && i + 1 < argc)
            dump_after = atoi(argv[++i]);
        else
            want = argv[i];
    }

    match_t m;
    map_geo_t g;
    vis_t v;
    std::string err;
    auto t0 = clk::now();
    if (!model::build(m, argv[2], err)) {
        printf("cant read demo: %s\n", err.c_str());
        return 1;
    }

    auto t1 = clk::now();
    if (!geo::load_map(g, m.map, err)) {
        printf("cant load map %s: %s\n", m.map.c_str(), err.c_str());
        return 1;
    }

    std::string speed_err;
    weapons::load(finder::game_dir(), speed_err);
    auto t2 = clk::now();
    vis::build(v, m, g, 4);
    auto t3 = clk::now();
    g_m = &m;
    g_g = &g;
    g_v = &v;
    g_dt = m.tick_interval > 0 ? m.tick_interval : 1.0 / 64;
    g_rounds = perf::rounds(m);
    g_sounds.assign(64, {});
    g_fires.assign(64, {});
    for (const sound_t& s : m.sounds)
        if (s.slot >= 0 && s.slot < 64)
            g_sounds[s.slot].push_back(s);

    for (const fire_t& f : m.fires)
        if (f.slot >= 0 && f.slot < 64)
            g_fires[f.slot].push_back({ f.tick, f.item });

    for (int i = 0; i < 64; i++) {
        std::stable_sort(g_sounds[i].begin(), g_sounds[i].end(), [](const sound_t& a, const sound_t& b) { return a.tick < b.tick; });
        std::sort(g_fires[i].begin(), g_fires[i].end());
    }

    printf("%s  %s  %zu rounds  tick %.5f\n", argv[2], m.map.c_str(), g_rounds.size(), g_dt);
    for (size_t i = 0; i < g_rounds.size() && getenv("CHEAT_ROUNDS"); i++)
        printf("  round %d..%d (%d ticks)\n", g_rounds[i].first, g_rounds[i].second, g_rounds[i].second - g_rounds[i].first);

    FILE* fp = prefix.empty() ? nullptr : fopen((prefix + ".players.tsv").c_str(), "ab");
    FILE* fs = prefix.empty() ? nullptr : fopen((prefix + ".samples.tsv").c_str(), "ab");
    for (const player_t& pl : m.players) {
        if (pl.slot < 0 || !pl.steamid || (!want.empty() && pl.name != want && std::to_string(pl.steamid) != want))
            continue;

        if (dump_tick >= 0) {
            dump(pl.slot, dump_tick, dump_before, dump_after);
            continue;
        }

        out_t out;
        perf_t pf;
        double sens = input::sens(m, pl.slot);
        perf::measure(m, &g, &v, pl.slot, pf);
        if (!pf.rounds)
            continue;

        trigger(pl.slot, out);
        // two of ten matchmaking players sat 29% and 50% off the grid, so the grid only counts for players who are on it
        grid(pl.slot, sens * M_YAW, out);
        flicks(pl.slot, out.stat["grid_off"] >= 0 && out.stat["grid_off"] < 0.001 ? sens * M_YAW : 0, out);
        track(pl.slot, out);
        kills(pl.slot, pf, out);
        reversals(pl.slot, out);
        jumps(pl.slot, out);
        shots_t sh = input::shots(m, pl.slot);
        swings_t sw = input::swings(m, pl.slot);
        out.stat["cs_n"] = sh.stops;
        out.stat["counter_strafe"] = sh.stops ? (double)sh.stopped / sh.stops : -1;
        out.stat["first_shot"] = sh.first ? (double)sh.first_hits / sh.first : -1;
        out.stat["head_hits"] = pf.value[ps_head_hits];
        out.stat["accuracy"] = pf.value[ps_accuracy];
        out.stat["swing"] = sw.total ? (double)sw.good / sw.total : -1;
        out.stat["adr"] = pf.value[ps_adr];
        out.stat["kast"] = pf.value[ps_kast];
        std::map<std::string, double>& st = out.stat;
        printf("\n%s  %llu  sens %.3f  rounds %d  kills %d  ttd %.0f  reaction %.0f  placement %.2f\n", pl.name.c_str(), (unsigned long long)pl.steamid, sens, pf.rounds, pf.kills, pf.value[ps_ttd], pf.value[ps_reaction], pf.value[ps_placement]);
        printf("  trigger  clicks %.0f, on a body %.0f, wait p10/med/p90 %.0f/%.0f/%.0f ms, still crosshair %.0f (median %.0f ms, under 100 ms: %.0f)\n", st["clicks"], st["clicks_on"], st["dwell_p10"], st["dwell_med"], st["dwell_p90"], st["still_n"], st["still_med"], st["still_fast"]);
        printf("  aim      turns %.0f, time p10/med %.0f/%.0f ms, speed p90 %.0f deg/s, snaps %.0f, began unseen %.0f, off-grid steps %.4f%% of %.0f (over 1 deg: %.0f)\n", st["flicks"], st["flick_p10_ms"], st["flick_med_ms"], st["flick_speed_p90"], st["flick_snaps"], st["flick_blind"], st["grid_off"] * 100.0, st["grid_steps"], st["grid_big"]);
        printf("  contact  first hits %.0f, under 250 ms: %.0f (no info: %.0f), median turn toward the enemy before he appears %+.1f deg, pre-aimed without info %.0f\n", st["hits_n"], st["fast_hits"], st["fast_cold"], st["pre_gain_med"], st["pre_turns"]);
        printf("  jumps    steps over 3 deg in one tick %.0f, landing on an enemy in sight %.0f, behind cover %.0f, zigzags %.0f (%.1f per minute alive)\n", st["jump_big"], st["jump_seen"], st["jump_hidden"], st["zig"], st["zig_per_min"]);
        printf("  follow   enemy turned around while tracked %.0f times, view followed after p25/med/p75 %.0f/%.0f/%.0f ms\n", st["rev_n"], st["rev_p25"], st["rev_med"], st["rev_p75"]);
        printf("  wall     follows %.0f for %.1f s (%.2f s per 10 min alive; with info %.1f s), kills through cover %.0f (no info: %.0f), cold placement %.2f deg over %.0f (under 2 deg: %.0f)\n", st["track_n"], st["track_s"], st["track_per_10min"], st["track_info_s"], st["cover_kills"], st["cover_blind"], st["cold_placement"], st["cold_n"], st["cold_under2"]);
        std::stable_sort(out.moments.begin(), out.moments.end(), [](const moment_t& a, const moment_t& b) { return a.score > b.score; });
        for (size_t i = 0; i < out.moments.size() && (int)i < top; i++) {
            double clock = 0;
            int round = round_of(out.moments[i].tick, clock);
            printf("    tick %-7d round %-2d %3d:%02d  %s\n", out.moments[i].tick, round, (int)clock / 60, (int)clock % 60, out.moments[i].text.c_str());
        }

        if (fp) {
            fprintf(fp, "%s\t%s\t%llu\t%s\t%d\t%d\t%.3f\t%.3f\t%.3f\t%.4f", argv[2], m.map.c_str(), (unsigned long long)pl.steamid, pl.name.c_str(), pf.rounds, pf.kills, sens, pf.value[ps_ttd], pf.value[ps_reaction], pf.value[ps_placement]);
            for (auto& [k, x] : st)
                fprintf(fp, "\t%s=%.6g", k.c_str(), x);

            fprintf(fp, "\n");
        }

        for (const row_t& r : out.rows) {
            if (!fs)
                break;

            fprintf(fs, "%s\t%llu\t%s\t%d\t%llu", argv[2], (unsigned long long)pl.steamid, r.kind, r.tick, (unsigned long long)(r.other >= 0 ? m.players[r.other].steamid : 0));
            for (double x : r.v)
                fprintf(fs, "\t%.6g", x);

            fprintf(fs, "\n");
        }
    }

    if (fp)
        fclose(fp);
    if (fs)
        fclose(fs);

    auto t4 = clk::now();
    auto span = [](clk::time_point a, clk::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    printf("\nparse %.0f ms, map %.0f ms, sight table %.0f ms, signals %.0f ms\n", span(t0, t1), span(t1, t2), span(t2, t3), span(t3, t4));
    return 0;
}
