#pragma once
#include "launcher_shortcut.h"
#include "center_launchers.h"
#include <cwctype>
namespace touchtoys::app {
inline std::optional<std::vector<WORD>> ParseLauncherChord(std::wstring_view text){
    if(text.empty()||text.size()>512)return {};
    std::vector<WORD> keys;
    for(size_t start=0;;){
        auto end=text.find(L'+',start);if(end==text.npos)end=text.size();
        std::wstring token(text.substr(start,end-start));
        auto first=token.find_first_not_of(L" "),last=token.find_last_not_of(L" ");
        if(first==token.npos)return {};
        token=token.substr(first,last-first+1);
        for(auto& c:token)c=wchar_t(towupper(c));
        WORD key{};
        if(token.size()==1&&((token[0]>=L'A'&&token[0]<=L'Z')||(token[0]>=L'0'&&token[0]<=L'9')))key=WORD(token[0]);
        else if(token==L"CTRL"||token==L"CONTROL")key=VK_CONTROL;
        else if(token==L"SHIFT")key=VK_SHIFT;
        else if(token==L"ALT")key=VK_MENU;
        else if(token==L"WIN")key=VK_LWIN;
        else if(token==L"ENTER")key=VK_RETURN;
        else if(token==L"SPACE")key=VK_SPACE;
        else if(token==L"TAB")key=VK_TAB;
        else if(token==L"ESC")key=VK_ESCAPE;
        else if(token==L"DELETE")key=VK_DELETE;
        else if(token==L"BACKSPACE")key=VK_BACK;
        else if(token==L"LEFT")key=VK_LEFT;
        else if(token==L"RIGHT")key=VK_RIGHT;
        else if(token==L"UP")key=VK_UP;
        else if(token==L"DOWN")key=VK_DOWN;
        else if(token==L"HOME")key=VK_HOME;
        else if(token==L"END")key=VK_END;
        else if(token==L"PGUP")key=VK_PRIOR;
        else if(token==L"PGDN")key=VK_NEXT;
        else if(token[0]==L'F'&&token.size()>=2&&token.size()<=3){
            unsigned n{};for(size_t i=1;i<token.size();++i){if(token[i]<L'0'||token[i]>L'9')return {};n=n*10+unsigned(token[i]-L'0');}
            if(n<1||n>24)return {};key=WORD(VK_F1+n-1);
        }else if(token.size()==4&&token.starts_with(L"0X")){
            for(size_t i=2;i<4;++i){auto c=token[i];if(c>=L'0'&&c<=L'9')key=WORD(key*16+c-L'0');else if(c>=L'A'&&c<=L'F')key=WORD(key*16+c-L'A'+10);else return {};}
        }else return {};
        if(std::find(keys.begin(),keys.end(),key)!=keys.end()||keys.size()>=32)return {};
        keys.push_back(key);
        if(end==text.size())break;
        start=end+1;
    }
    if(!KeyboardLauncherSupported({input::CustomKind::Shortcut,{},keys}))return {};
    return keys;
}
inline std::wstring FormatLauncherChord(const std::vector<WORD>& keys){
    std::wstring result;
    for(auto key:keys){
        if(!result.empty())result+=L" + ";
        if(key==VK_CONTROL)result+=L"Ctrl";
        else if(key==VK_SHIFT)result+=L"Shift";
        else if(key==VK_MENU)result+=L"Alt";
        else if(key==VK_LWIN)result+=L"Win";
        else if((key>='A'&&key<='Z')||(key>='0'&&key<='9'))result+=wchar_t(key);
        else{wchar_t code[16]{};swprintf_s(code,L"0x%02X",unsigned(key));result+=code;}
    }
    return result;
}
inline bool LauncherPropertyText(std::wstring_view value,size_t limit,bool emptyAllowed){
    if(value.empty())return emptyAllowed;
    return !value.empty()&&!LauncherText(std::wstring(value),limit).empty();
}
}