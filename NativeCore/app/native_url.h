#pragma once
#include <windows.h>
#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <cstdint>
#include <cstring>
#include <utility>
#include "../input/indicator_bindings.h"
namespace touchtoys::app {
using input::IndicatorCommand;
inline constexpr std::array<std::pair<std::wstring_view,IndicatorCommand>,10> NativeUrlCommands{{
    {L"ControlCenter",IndicatorCommand::ControlCenter},{L"Touchpad",IndicatorCommand::Touchpad},
    {L"Wheel",IndicatorCommand::Wheel},{L"Stage",IndicatorCommand::Stage},
    {L"Overview",IndicatorCommand::Overview},{L"ArkToggle",IndicatorCommand::ArkToggle},
    {L"BallToggle",IndicatorCommand::BallToggle},{L"VirtualDial",IndicatorCommand::VirtualDial},
    {L"Gamepad",IndicatorCommand::Gamepad},{L"AppSettings",IndicatorCommand::AppSettings}
}};
constexpr wchar_t UrlLower(wchar_t c)noexcept{return c>=L'A'&&c<=L'Z'?c+32:c;}
constexpr bool UrlEqual(std::wstring_view a,std::wstring_view b)noexcept{
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i)if(UrlLower(a[i])!=UrlLower(b[i]))return false;
    return true;
}
constexpr bool UrlStarts(std::wstring_view s,std::wstring_view p)noexcept{return s.size()>=p.size()&&UrlEqual(s.substr(0,p.size()),p);}
constexpr int UrlHex(wchar_t c)noexcept{c=UrlLower(c);return c>=L'0'&&c<=L'9'?c-L'0':c>=L'a'&&c<=L'f'?c-L'a'+10:-1;}
inline std::optional<IndicatorCommand> ParseNativeUrl(std::wstring_view url)noexcept{
    if(url.size()>128||!UrlStarts(url,L"touchtoys://"))return {};
    url.remove_prefix(12);
    if(UrlEqual(url,L"native-settings"))return IndicatorCommand::AppSettings;
    const auto slash=url.find(L'/');if(slash==url.npos)return {};
    const auto host=url.substr(0,slash);
    if(!UrlEqual(host,L"builtin")&&!UrlEqual(host,L"command"))return {};
    url.remove_prefix(slash+1);
    while(!url.empty()&&url.back()==L'/')url.remove_suffix(1);
    std::array<wchar_t,32> decoded{};size_t n{};
    for(size_t i=0;i<url.size();++i){
        auto c=url[i];
        if(c==L'%'){
            if(i+2>=url.size())return {};
            int a=UrlHex(url[++i]),b=UrlHex(url[++i]);if(a<0||b<0)return {};
            c=static_cast<wchar_t>(a*16+b);
        }
        if(!((c>=L'A'&&c<=L'Z')||(c>=L'a'&&c<=L'z'))||n==decoded.size())return {};
        decoded[n++]=c;
    }
    for(auto [name,command]:NativeUrlCommands)if(UrlEqual({decoded.data(),n},name))return command;
    return {};
}
struct NativeUrlActivation{bool requested{};std::optional<IndicatorCommand> command;};
inline NativeUrlActivation ParseNativeUrlArgs(std::span<const std::wstring_view> args)noexcept{
    bool requested=false;
    for(auto a:args)requested|=UrlEqual(a,L"--uri")||UrlStarts(a,L"touchtoys:");
    if(!requested)return {};
    if(args.size()==1)return {true,ParseNativeUrl(args[0])};
    if(args.size()==2&&UrlEqual(args[0],L"--uri"))return {true,ParseNativeUrl(args[1])};
    return {true,{}};
}
inline constexpr ULONG_PTR NativeUrlCopyId=0x54545552; // TTUR
inline constexpr UINT NativeUrlWakeMessage=WM_APP+96;
inline std::optional<IndicatorCommand> DecodeNativeUrlCopy(const COPYDATASTRUCT* data)noexcept{
    if(!data||data->dwData!=NativeUrlCopyId||data->cbData!=sizeof(uint32_t)||!data->lpData)return {};
    uint32_t value{};std::memcpy(&value,data->lpData,sizeof(value));
    for(auto [name,command]:NativeUrlCommands)if(value==static_cast<uint32_t>(command))return command;
    return {};
}
// One owner-thread slot, no new worker/timer, no synchronous modal execution in WM_COPYDATA.
class NativeUrlMailbox{
    std::optional<IndicatorCommand> pending_;
    bool busy_{},closed_{};
public:
    template<class Wake>bool Queue(IndicatorCommand command,Wake wake){
        if(closed_||busy_||pending_)return false;
        pending_=command;if(wake())return true;
        pending_.reset();return false;
    }
    std::optional<IndicatorCommand> Take()noexcept{
        if(closed_||busy_||!pending_)return {};
        busy_=true;return std::exchange(pending_,{});
    }
    void Complete()noexcept{busy_=false;}
    void Cancel()noexcept{pending_.reset();}
    void Seal()noexcept{closed_=true;Cancel();}
    bool Confirmed()const noexcept{return closed_&&!busy_&&!pending_;}
};
}
