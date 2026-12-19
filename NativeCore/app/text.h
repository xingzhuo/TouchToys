#pragma once
#include <winrt/base.h>
#include <array>
#include <map>
#include <string>
#include <string_view>

namespace touchtoys::app {
class Translations {
    std::map<std::wstring,std::array<std::wstring,7>,std::less<>> rows_;
    int column_=-1;
public:
    Translations() {
        auto module=GetModuleHandleW(nullptr);
        auto resource=FindResourceW(module,MAKEINTRESOURCEW(101),RT_RCDATA);
        if (!resource) return;
        auto bytes=static_cast<const char*>(LockResource(LoadResource(module,resource)));
        if (!bytes) return;
        std::string_view file(bytes,SizeofResource(module,resource));
        while (!file.empty()) {
            auto end=file.find('\n');
            auto line=file.substr(0,end);
            file.remove_prefix(end==file.npos ? file.size() : end+1);
            if (!line.empty() && line.back()=='\r') line.remove_suffix(1);
            std::array<std::wstring,8> cells;
            size_t count=0;
            while (count<cells.size()) {
                auto tab=line.find('\t');
                cells[count++]=winrt::to_hstring(line.substr(0,tab));
                if (tab==line.npos) break;
                line.remove_prefix(tab+1);
            }
            if (count!=8 || cells[0].empty()) continue;
            std::array<std::wstring,7> values;
            std::move(cells.begin()+1,cells.end(),values.begin());
            rows_.try_emplace(std::move(cells[0]),std::move(values));
        }
    }
    bool Language(std::wstring code) {
        if (code.empty() || code==L"system") {
            wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
            LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(),SORT_DEFAULT),name,ARRAYSIZE(name),0);
            code=name;
        }
        for (auto& ch:code) ch=static_cast<wchar_t>(towlower(ch));
        int column=-1;
        if (code.starts_with(L"zh")) {
            if (code.find(L"tw")!=code.npos || code.find(L"hk")!=code.npos ||
                code.find(L"mo")!=code.npos || code.find(L"hant")!=code.npos) column=0;
        } else {
            auto base=code.substr(0,code.find(L'-'));
            constexpr const wchar_t* names[]={L"en",L"ja",L"ko",L"de",L"fr",L"es"};
            for (int i=0;i<6;++i) if (base==names[i]) column=i+1;
        }
        return std::exchange(column_,column)!=column;
    }
    const wchar_t* Get(const wchar_t* key) const {
        auto it=rows_.find(key);
        if (column_<0 || it==rows_.end()) return key;
        auto& row=it->second;
        return row[column_].empty() ? (row[1].empty() ? key : row[1].c_str()) : row[column_].c_str();
    }
};
inline Translations& Catalog() { static Translations translations; return translations; }
inline const wchar_t* Tr(const wchar_t* key) { return Catalog().Get(key); }
}