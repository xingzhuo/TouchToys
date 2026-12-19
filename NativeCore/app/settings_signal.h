#pragma once
#include <sddl.h>
#include <vector>

namespace touchtoys::app {
// Connection itself is the complete v1 reload message. No paths, commands or
// settings bytes are accepted from the client.
class SettingsSignal {
    winrt::handle event_, pipe_;
    OVERLAPPED connect_{};
    bool waiting_{};

    void Listen() {
        ResetEvent(event_.get());
        connect_ = {};
        connect_.hEvent = event_.get();
        if (ConnectNamedPipe(pipe_.get(), &connect_)) SetEvent(event_.get());
        else {
            auto error = GetLastError();
            if (error == ERROR_IO_PENDING) waiting_ = true;
            else if (error == ERROR_PIPE_CONNECTED) SetEvent(event_.get());
            else winrt::throw_last_error();
        }
    }
public:
    SettingsSignal() {
        HANDLE raw{};
        winrt::check_bool(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw));
        winrt::handle token{raw};
        DWORD size{};
        GetTokenInformation(raw, TokenUser, nullptr, 0, &size);
        std::vector<BYTE> user(size);
        winrt::check_bool(GetTokenInformation(raw, TokenUser, user.data(), size, &size));
        PWSTR text{};
        winrt::check_bool(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &text));
        std::unique_ptr<void, decltype(&LocalFree)> sid(text, LocalFree);
        DWORD session{};
        winrt::check_bool(ProcessIdToSessionId(GetCurrentProcessId(), &session));
        std::wstring name = L"\\\\.\\pipe\\TouchToys.Reload.v1." + std::to_wstring(session) + L"." + text;
        auto acl = std::wstring(L"D:P(A;;GA;;;") + text + L")";
        PSECURITY_DESCRIPTOR descriptor{};
        winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1, &descriptor, nullptr));
        std::unique_ptr<void, decltype(&LocalFree)> sd(descriptor, LocalFree);
        SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
        event_.attach(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event_) winrt::throw_last_error();
        pipe_.attach(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED |
            FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, 1, 0, &security));
        if (!pipe_) winrt::throw_last_error();
        Listen();
    }
    ~SettingsSignal() {
        if (waiting_) {
            CancelIoEx(pipe_.get(), &connect_);
            DWORD ignored{};
            GetOverlappedResult(pipe_.get(), &connect_, &ignored, TRUE);
        }
    }
    HANDLE Event() const { return event_.get(); }
    void Rearm() {
        if (waiting_) {
            DWORD ignored{};
            GetOverlappedResult(pipe_.get(), &connect_, &ignored, FALSE);
            waiting_ = false;
        }
        DisconnectNamedPipe(pipe_.get());
        Listen();
    }
};
}