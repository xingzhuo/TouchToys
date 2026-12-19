#pragma once

namespace touchtoys::app::SupervisorTiming {
// Existing Windows wait and retry budgets (milliseconds). Equal values do
// not imply equal policy: ready, cleanup and cancellation are distinct.
inline constexpr unsigned long CoreStatusReadyMs=12'000;
inline constexpr unsigned long CoreStatusRetryMs=100;
inline constexpr unsigned CoreStatusStableSamples=2;
inline constexpr unsigned CoreColdStartAttempts=2;
inline constexpr unsigned long CoreCreateFailureRetryMs=250;
inline constexpr unsigned long CoreEarlyExitRetryMs=300;

inline constexpr unsigned long CoreInboundHandleTransferMs=4'000;
inline constexpr unsigned long CoreInboundHandleRetryMs=10;
inline constexpr unsigned long CoreHandoffReadyMs=20'000;
inline constexpr unsigned long CoreHandoffCancellationMs=3'000;
inline constexpr unsigned long HostPredecessorExitMs=75'000;

inline constexpr unsigned long HostHandoffReadyMs=20'000;
inline constexpr unsigned long HostHandoffCancellationMs=20'000;
inline constexpr unsigned long CorePredecessorExitMs=25'000;
inline constexpr unsigned long HostHandoffRetryMs=300;
inline constexpr unsigned long HostFallbackApprovalMs=30'000;
inline constexpr unsigned long ManualCoreLauncherReplyMs=20'000;

// Configured supervisor's independent active-feature deadlines.
inline constexpr unsigned long ActiveHostReadyMs=20'000;
inline constexpr unsigned long ActiveHostCleanupMs=60'000;
inline constexpr unsigned long SlateSettleMs=1'000;

// Window-message reply bounds; separate from process lifetime waits.
inline constexpr unsigned long BusyPipeCleanupReplyMs=500;
inline constexpr unsigned long CoreControlReplyMs=500;
inline constexpr unsigned long HostStandbyControlReplyMs=3'000;
}