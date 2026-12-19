#pragma once
#include <windows.h>
#include <imm.h>
#include <optional>
#include <utility>
namespace touchtoys::input {
inline bool EnglishInputMode(LANGID language,bool hasIme,DWORD conversion) noexcept {
    return PRIMARYLANGID(language)==LANG_ENGLISH||(hasIme&&!(conversion&IME_CMODE_NATIVE));
}
// Pure policy shared by the real layout/IME operations and recording tests.
template<class T,class Allowed,class Read,class Write>
bool RestoreLanguageValue(const T& original,Allowed allowed,Read read,Write write) noexcept {
    if(!allowed())return false;
    const auto current=read();
    if(!current)return false;
    if(*current==original)return allowed();
    if(!allowed()||!write(original)||!allowed())return false;
    const auto restored=read();
    return restored&&*restored==original&&allowed();
}
class LanguageRestoreAttempt {
    bool accepted_{},releaseFault_{};
public:
    void Accepted(WORD k,bool down) noexcept {if(down&&k&&k<256)accepted_=true;}
    void ReleaseFault() noexcept {releaseFault_=true;}
    bool Attempted()const noexcept{return accepted_;}
    template<class Restore> bool Finish(Restore restore)const noexcept {
        const bool restored=!accepted_||restore();
        return restored&&!releaseFault_;
    }
};
inline bool LanguageWindowMatches(HWND window,DWORD thread,DWORD pid) noexcept {
    DWORD actualPid{};
    return window&&IsWindow(window)&&GetWindowThreadProcessId(window,&actualPid)==thread&&actualPid==pid;
}
inline HWND LanguageFocus(DWORD thread,HWND window) noexcept {
    GUITHREADINFO gui{sizeof(gui)};
    return GetGUIThreadInfo(thread,&gui)?(gui.hwndFocus?gui.hwndFocus:window):nullptr;
}
template<class Allowed>
bool EnsureForegroundEnglish(HWND window,DWORD expectedPid,Allowed allowed) noexcept {
    // Refusal before an attempted OS mutation is not failed restoration.
    if(!allowed()||!window||GetForegroundWindow()!=window)return true;
    DWORD pid{};const DWORD thread=GetWindowThreadProcessId(window,&pid);
    if(!thread||pid!=expectedPid||pid==GetCurrentProcessId())return true;
    const auto focus=LanguageFocus(thread,window);
    auto current=[&]{return allowed()&&GetForegroundWindow()==window&&LanguageWindowMatches(window,thread,pid)&&
        LanguageFocus(thread,window)==focus&&LanguageWindowMatches(focus,thread,pid);};
    if(!current())return true;
    const auto layout=GetKeyboardLayout(thread);
    DWORD conversion{},sentence{};bool hasIme=false;
    if(auto ime=ImmGetContext(focus)){
        hasIme=ImmGetConversionStatus(ime,&conversion,&sentence)!=FALSE;
        if(!ImmReleaseContext(focus,ime))return false;
    }
    if(EnglishInputMode(LOWORD(reinterpret_cast<ULONG_PTR>(layout)),hasIme,conversion))return true;
    if(!current())return true;
    // Explicit configured action, not a temporary layout lease. Never unload
    // a system layout which could still be in use by another application.
    const auto english=LoadKeyboardLayoutW(L"00000409",KLF_NOTELLSHELL);
    if(!english||!current())return false;
    if(GetKeyboardLayout(thread)==english)return current();
    DWORD_PTR result{};
    return SendMessageTimeoutW(window,WM_INPUTLANGCHANGEREQUEST,0,reinterpret_cast<LPARAM>(english),
        SMTO_ABORTIFHUNG|SMTO_BLOCK,30,&result)!=0&&current()&&GetKeyboardLayout(thread)==english&&current();
}
class InputLanguageScope {
    HWND window_{},focus_{};
    DWORD thread_{},pid_{};
    HKL layout_{};
    DWORD conversion_{},sentence_{};
    bool hasIme_{},open_{},captured_{},required_{};
    LanguageRestoreAttempt attempt_;
    template<class Allowed> bool Current(Allowed allowed)const noexcept {
        return allowed()&&GetForegroundWindow()==window_&&LanguageWindowMatches(window_,thread_,pid_)&&
            LanguageFocus(thread_,window_)==focus_&&LanguageWindowMatches(focus_,thread_,pid_);
    }
public:
    template<class Allowed> explicit InputLanguageScope(bool keyboard,Allowed allowed) noexcept {
        if(!keyboard)return;
        if(!allowed()){required_=true;return;}
        window_=GetForegroundWindow();
        thread_=GetWindowThreadProcessId(window_,&pid_);
        if(!window_||!thread_){required_=true;return;}
        if(pid_==GetCurrentProcessId())return;
        required_=true;
        layout_=GetKeyboardLayout(thread_);focus_=LanguageFocus(thread_,window_);
        if(!layout_||!Current(allowed))return;
        if(auto ime=ImmGetContext(focus_)) {
            hasIme_=ImmGetConversionStatus(ime,&conversion_,&sentence_)!=FALSE;
            open_=ImmGetOpenStatus(ime)!=FALSE;
            if(!ImmReleaseContext(focus_,ime))attempt_.ReleaseFault();
            if(!hasIme_)return;
        }
        captured_=Current(allowed);
    }
    InputLanguageScope(const InputLanguageScope&)=delete;
    void Accepted(WORD k,bool down)noexcept{attempt_.Accepted(k,down);}
    bool Attempted()const noexcept{return attempt_.Attempted();}
    template<class Allowed> bool Restore(Allowed allowed) noexcept {
        return attempt_.Finish([&]{
            if(!required_)return true;
            if(!captured_)return false;
            auto current=[&]{return Current(allowed);};
            if(!RestoreLanguageValue(layout_,current,[&]()->std::optional<HKL>{
                const auto value=GetKeyboardLayout(thread_);return value?std::optional<HKL>{value}:std::nullopt;
            },[&](HKL value){
                DWORD_PTR result{};
                return SendMessageTimeoutW(window_,WM_INPUTLANGCHANGEREQUEST,0,reinterpret_cast<LPARAM>(value),
                    SMTO_ABORTIFHUNG|SMTO_BLOCK,50,&result)!=0;
            }))return false;
            if(!hasIme_)return true;
            if(!current())return false;
            const auto ime=ImmGetContext(focus_);
            if(!ime)return false;
            using Conversion=std::pair<DWORD,DWORD>;
            auto readConversion=[&]()->std::optional<Conversion>{
                DWORD c{},s{};if(!ImmGetConversionStatus(ime,&c,&s))return std::nullopt;
                return Conversion{c,s};
            };
            auto readOpen=[&]()->std::optional<bool>{return ImmGetOpenStatus(ime)!=FALSE;};
            const Conversion original{conversion_,sentence_};
            const bool restored=RestoreLanguageValue(original,current,readConversion,[&](Conversion value){
                return ImmSetConversionStatus(ime,value.first,value.second)!=FALSE;
            })&&RestoreLanguageValue(open_,current,readOpen,[&](bool value){
                return ImmSetOpenStatus(ime,value?TRUE:FALSE)!=FALSE;
            })&&current()&&readConversion()==original&&readOpen()==open_&&current();
            const bool released=ImmReleaseContext(focus_,ime)!=FALSE;
            return restored&&released;
        });
    }
};
}
