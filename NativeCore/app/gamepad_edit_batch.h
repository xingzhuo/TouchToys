#pragma once
#include "overlay_settings_patch.h"
#include <set>
#include <vector>
#include <optional>
#include <utility>
namespace touchtoys::app {
struct GamepadEditCommit {
    GUID revision{};
    uint64_t epoch{};
    std::vector<std::string> patches;
};
// Staged native geometry only. All patches apply to one detached snapshot;
// a failure discards the whole batch before the sole writer sees it.
inline std::optional<std::string> ApplyGamepadEditBatch(std::string_view snapshot,
    const std::vector<std::string>& patches) noexcept {
    try {
        if(snapshot.size()>8u*1024*1024||patches.size()>97)return {};
        auto root=JsonObject::Parse(winrt::to_hstring(snapshot));
        std::set<std::pair<std::wstring,uint32_t>> seen;
        std::optional<uint32_t> layout;
        for(const auto& bytes:patches){
            if(bytes.empty()||bytes.size()>4096)return {};
            auto edit=JsonObject::Parse(winrt::to_hstring(bytes));
            if(edit.GetNamedNumber(L"Version",0)!=2||edit.GetNamedString(L"Operation",L"")!=L"GamepadGeometry"||
                !edit.HasKey(L"Target")||!edit.GetNamedString(L"Target").empty())return {};
            double index{},slot{};
            if(!Number(edit,L"Layout",index,0,127,true)||!Number(edit,L"Index",slot,0,63,true))return {};
            if(layout&&*layout!=uint32_t(index))return {};
            layout=uint32_t(index);
            auto kind=edit.GetNamedString(L"Kind");
            if(kind==L"Selector"&&slot!=0)return {};
            if(!seen.emplace(std::wstring(kind),uint32_t(slot)).second||!ExtendedOverlayPatch(root,edit))return {};
        }
        if(patches.empty())return std::string(snapshot);
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
}