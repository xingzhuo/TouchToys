#pragma once
#include "stage_tasks.h"

namespace touchtoys::shell {
// The marker lives on the target window, so it survives a resident crash and
// disappears when that window is destroyed. No saved numeric HWND is replayed.
inline constexpr wchar_t ParkingProperty[] = L"TouchToys.Native.Stage.Parked.v1.{6884F534-3311-4616-94C3-7B81DC4236CD}";

inline bool Parked(HWND hwnd) {
    DWORD pid{};
    if (!GetWindowThreadProcessId(hwnd,&pid)) return false;
    return reinterpret_cast<ULONG_PTR>(GetPropW(hwnd,ParkingProperty)) == pid;
}
inline bool RestoreParked(HWND hwnd) {
    if (!Parked(hwnd)) return true;
    if (IsIconic(hwnd)) {
        DWORD_PTR result{};
        if (!SendMessageTimeoutW(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0,
            SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 300, &result) || IsIconic(hwnd)) return false;
    }
    RemovePropW(hwnd,ParkingProperty);
    return true;
}
inline bool RestoreParkedWindows() {
    bool restored = true;
    EnumWindows([](HWND hwnd, LPARAM state)->BOOL {
        if (!RestoreParked(hwnd)) *reinterpret_cast<bool*>(state)=false;
        return TRUE;
    },reinterpret_cast<LPARAM>(&restored));
    return restored;
}
inline bool ParkTask(const Task& task) {
    std::vector<HWND> changed;
    for (const auto& tile : task) {
        if (!tile.Alive() || IsIconic(tile.hwnd) || Parked(tile.hwnd)) continue;
        if (!SetPropW(tile.hwnd,ParkingProperty,reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(tile.pid)))) {
            for (HWND h:changed) RestoreParked(h);
            return false;
        }
        DWORD_PTR ignored{};
        if (!SendMessageTimeoutW(tile.hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0,
                SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,300,&ignored)) {
            // A timed-out recipient may still finish handling the message.
            // Retain its marker so exit or the next startup can recover it.
            for (HWND h:changed) RestoreParked(h);
            return false;
        }
        if (!IsIconic(tile.hwnd)) {
            RemovePropW(tile.hwnd,ParkingProperty);
            for (HWND h:changed) RestoreParked(h);
            return false;
        }
        changed.push_back(tile.hwnd);
    }
    return !changed.empty();
}
}