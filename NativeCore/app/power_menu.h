#pragma once
#include <powrprof.h>
#include "text.h"

namespace touchtoys::app {
template<class Guard>
DWORD SelectPowerAction(HWND owner, HWND button,Guard&& allowed,bool& released) {
    released=true;if(!allowed())return 0;
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    AppendMenuW(menu, MF_STRING, 1, touchtoys::app::Tr(L"锁定"));
    AppendMenuW(menu, MF_STRING, 2, touchtoys::app::Tr(L"睡眠"));
    AppendMenuW(menu, MF_STRING | (IsPwrHibernateAllowed() ? 0 : MF_GRAYED), 3, touchtoys::app::Tr(L"休眠"));
    AppendMenuW(menu, MF_STRING, 4, touchtoys::app::Tr(L"关机"));
    AppendMenuW(menu, MF_STRING, 5, touchtoys::app::Tr(L"重启"));
    RECT bounds{};
    GetWindowRect(button, &bounds);
    UINT action = allowed()?TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
        bounds.left, bounds.bottom, 0, owner, nullptr):0;
    released=DestroyMenu(menu)!=FALSE;
    return allowed()?action:0;
}

template<class Guard>
bool ExecutePowerAction(DWORD action,Guard&& allowed,bool& restored) {
    restored=true;if(!allowed())return false;
    if (action == 1) return LockWorkStation() != FALSE;
    if (action < 2 || action > 5) return false;
    HANDLE raw{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw)) return false;
    winrt::handle token{raw};
    TOKEN_PRIVILEGES request{}, previous{};
    request.PrivilegeCount = 1;
    request.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &request.Privileges[0].Luid)) return false;
    DWORD size{};
    if (!AdjustTokenPrivileges(raw, FALSE, &request, sizeof(previous), &previous, &size) ||
        GetLastError() != ERROR_SUCCESS) return false;
    bool ok = allowed()&&(action <= 3 ? SetSuspendState(action == 3, FALSE, FALSE) != FALSE :
        ExitWindowsEx(action == 4 ? EWX_POWEROFF : EWX_REBOOT, SHTDN_REASON_FLAG_PLANNED) != FALSE);
    restored=AdjustTokenPrivileges(raw, FALSE, &previous, 0, nullptr, nullptr)&&GetLastError()==ERROR_SUCCESS;
    return ok;
}
}