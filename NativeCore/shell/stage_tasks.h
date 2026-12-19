#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace touchtoys::shell {
struct Tile {
    HWND hwnd{};
    DWORD pid{};
    std::wstring title;
    RECT frame{}, restore{};
    bool Alive() const {
        DWORD current{};
        return GetWindowThreadProcessId(hwnd, &current) && pid == current;
    }
};
using Task = std::vector<Tile>;

inline double Area(RECT r) {
    return double(std::max(0L, r.right-r.left)) * std::max(0L, r.bottom-r.top);
}

// Port of Core/TileGrouping: accept only near-complete, non-overlapping
// arrangements on one monitor. Preserve front-to-back enumeration order.
inline std::vector<size_t> Group(const std::vector<Tile>& tiles, const std::vector<size_t>& indices,
                                 RECT work, int tolerance) {
    std::vector<size_t> eligible;
    const double area = Area(work);
    if (!area) return {};
    for (size_t i : indices) {
        RECT r = tiles[i].frame;
        double fraction = Area(r)/area;
        if (fraction < .15 || fraction > .85 || r.left < work.left-tolerance ||
            r.top < work.top-tolerance || r.right > work.right+tolerance || r.bottom > work.bottom+tolerance)
            continue;
        eligible.push_back(i);
        if (eligible.size() == 12) break;
    }
    for (size_t first : eligible) {
        std::vector<size_t> group{first};
        RECT bounds = tiles[first].frame;
        double sum = Area(bounds);
        for (size_t i : eligible) {
            RECT r = tiles[i].frame;
            if (std::any_of(group.begin(), group.end(), [&](size_t j) {
                RECT overlap{};
                return IntersectRect(&overlap, &r, &tiles[j].frame) &&
                    Area(overlap) > .015 * std::min(Area(r), Area(tiles[j].frame));
            })) continue;
            group.push_back(i);
            sum += Area(r);
            UnionRect(&bounds, &bounds, &r);
            if (sum >= area*.90 && sum <= area*1.02 && abs(bounds.left-work.left)<=tolerance &&
                abs(bounds.top-work.top)<=tolerance && abs(bounds.right-work.right)<=tolerance &&
                abs(bounds.bottom-work.bottom)<=tolerance) return group;
        }
    }
    return {};
}

inline std::vector<Task> ReadTasks(bool groupTiles=true) {
    std::vector<Tile> tiles;
    EnumWindows([](HWND h, LPARAM data) -> BOOL {
        DWORD pid{};
        GetWindowThreadProcessId(h,&pid);
        DWORD cloaked{};
        if (!pid || pid == GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h,GW_OWNER) ||
            (GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW) || h==GetShellWindow() ||
            (SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked))
            return TRUE;
        wchar_t title[512]{};
        if (!GetWindowTextW(h,title,ARRAYSIZE(title)) || !wcscmp(title,L"Program Manager")) return TRUE;
        Tile tile{h,pid,title};
        if (GetWindowRect(h,&tile.restore) && !IsIconic(h)) {
            if (FAILED(DwmGetWindowAttribute(h,DWMWA_EXTENDED_FRAME_BOUNDS,&tile.frame,sizeof(RECT))))
                tile.frame=tile.restore;
        }
        reinterpret_cast<std::vector<Tile>*>(data)->push_back(std::move(tile));
        return TRUE;
    },reinterpret_cast<LPARAM>(&tiles));
    if (!groupTiles) {
        std::vector<Task> tasks;
        tasks.reserve(tiles.size());
        for (auto& tile:tiles) tasks.push_back({std::move(tile)});
        return tasks;
    }
    std::map<HMONITOR,std::vector<size_t>> monitors;
    for (size_t i=0;i<tiles.size();++i) {
        auto r=tiles[i].frame;
        if (Area(r)>0) monitors[MonitorFromPoint({(r.left+r.right)/2,(r.top+r.bottom)/2},
                                                 MONITOR_DEFAULTTONEAREST)].push_back(i);
    }
    std::map<size_t,std::vector<size_t>> groups;
    std::vector<bool> hidden(tiles.size());
    for (auto& [monitor, members] : monitors) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(monitor,&mi)) continue;
        UINT dx=96,dy=96;
        GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy);
        auto group=Group(tiles,members,mi.rcWork,MulDiv(16,dx,96));
        if (group.empty()) continue;
        for (size_t k=1;k<group.size();++k) hidden[group[k]]=true;
        groups[group.front()]=std::move(group);
    }
    std::vector<Task> tasks;
    for (size_t i=0;i<tiles.size();++i) {
        if (hidden[i]) continue;
        Task task;
        if (auto it=groups.find(i);it!=groups.end()) {
            for (size_t index:it->second) task.push_back(tiles[index]);
        } else task.push_back(tiles[i]);
        tasks.push_back(std::move(task));
    }
    return tasks;
}

inline void ActivateTask(const Task& task) {
    HWND first{};
    for (auto it=task.rbegin();it!=task.rend();++it) {
        if (!it->Alive()) continue;
        first=it->hwnd;
        ShowWindowAsync(first,task.size()==1 ? SW_MAXIMIZE : SW_RESTORE);
        if (task.size()>1) {
            RECT r=it->restore;
            SetWindowPos(first,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
                         SWP_NOACTIVATE|SWP_NOZORDER|SWP_ASYNCWINDOWPOS);
        }
    }
    if (first) SetForegroundWindow(first);
}
}