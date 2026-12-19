#pragma once
#include "indicator_taps.h"
#include "custom_action.h"
#include <array>
#include <string_view>
namespace touchtoys::input {
enum class IndicatorCommand { None, PreviousApp, NextApp, Overview, StartMenu, Desktop, ControlCenter, Stage, Custom, AppSettings, Wheel, BallToggle, ArkOn, ArkOff, ArkToggle, ArkMenu, ArkMove, Touchpad, VirtualDial, Gamepad };
struct IndicatorBindings {
    std::array<IndicatorCommand,6> actions{};
    std::array<CustomAction,6> custom{};
    bool operator==(const IndicatorBindings&) const=default;
    IndicatorCommand For(IndicatorAction a) const noexcept {
        const int i=static_cast<int>(a)-1;
        return i>=0 && i<6 ? actions[i] : IndicatorCommand::None;
    }
};
inline constexpr std::array<const wchar_t*,6> IndicatorKeys={L"Left",L"Right",L"Up",L"Down",L"Tap",L"DoubleTap"};
inline IndicatorCommand DecodeIndicator(bool enabled,double kind,std::wstring_view command) noexcept {
    if(!enabled || kind!=1) return IndicatorCommand::None;
    if(command==L"PreviousApp") return IndicatorCommand::PreviousApp;
    if(command==L"NextApp") return IndicatorCommand::NextApp;
    if(command==L"Overview") return IndicatorCommand::Overview;
    if(command==L"StartMenu") return IndicatorCommand::StartMenu;
    if(command==L"Desktop") return IndicatorCommand::Desktop;
    if(command==L"ControlCenter") return IndicatorCommand::ControlCenter;
    if(command==L"Stage") return IndicatorCommand::Stage;
    if(command==L"AppSettings") return IndicatorCommand::AppSettings;
    if(command==L"Wheel") return IndicatorCommand::Wheel;
    if(command==L"BallToggle") return IndicatorCommand::BallToggle;
    if(command==L"ArkOn") return IndicatorCommand::ArkOn;
    if(command==L"ArkOff") return IndicatorCommand::ArkOff;
    if(command==L"ArkToggle") return IndicatorCommand::ArkToggle;
    if(command==L"ArkMenu") return IndicatorCommand::ArkMenu;
    if(command==L"ArkMove") return IndicatorCommand::ArkMove;
    if(command==L"Touchpad" || command==L"VirtualTouchpad") return IndicatorCommand::Touchpad;
    if(command==L"VirtualDial") return IndicatorCommand::VirtualDial;
    if(command==L"Gamepad") return IndicatorCommand::Gamepad;
    return IndicatorCommand::None;
}
}
