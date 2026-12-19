#pragma once
#include <windows.h>
#include <string_view>

namespace touchtoys::app {
// WER offers a restart for a qualifying crash/hang, not for a clean exit
// or arbitrary termination. Never request update/reboot restart.
inline constexpr DWORD DormantRestartFlags=RESTART_NO_PATCH|RESTART_NO_REBOOT;
inline constexpr wchar_t RecoverTabletCoreFlag[]=L"--recover-dormant-tablet-core";
inline constexpr wchar_t RecoverManualCoreFlag[]=L"--recover-dormant-manual-core";
constexpr const wchar_t* DormantRestartCommand(bool manualStandby)noexcept{
    return manualStandby?RecoverManualCoreFlag:RecoverTabletCoreFlag;
}
constexpr bool CanArmDormantRestart(bool recoveredProcess,bool pendingExitClear,bool suppressed)noexcept{
    return !recoveredProcess&&pendingExitClear&&!suppressed;
}
}