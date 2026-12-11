#include "pch.h"

#include <windows.h>

#include <chrono>
#include <cstdio>

#include "geo/map.h"
#include "geo/vpk.h"

// loads every map vpk in the game folder: after a cs2 update this shows which maps broke
int maps_bench() {
    std::string dir = vpk::maps_dir();
    if (dir.empty()) {
        printf("cs2 maps dir not found\n");
        return 2;
    }

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "/*.vpk").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        printf("no vpk files in %s\n", dir.c_str());
        return 2;
    }

    int bad = 0, ok = 0;
    do {
        std::string name = fd.cFileName;
        name.resize(name.size() - 4);
        map_geo_t g;
        std::string err;
        auto t0 = std::chrono::steady_clock::now();
        bool loaded = geo::load_map(g, name, err);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (loaded) {
            printf("%-32s ok %9zu triangles %7.0f ms\n", name.c_str(), g.faces.size(), ms);
            ok++;
        } else {
            printf("%-32s FAILED %s\n", name.c_str(), err.c_str());
            bad++;
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    printf("%d loaded, %d failed\n", ok, bad);
    return bad ? 1 : 0;
}
