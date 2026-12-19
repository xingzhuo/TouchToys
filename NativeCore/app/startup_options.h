#pragma once
#include <span>
#include <string_view>
namespace touchtoys::app {
struct StartupOptions {
    bool productionDefault{},backgroundStart{},hybridUi{};
    bool manualTest{},standalone{},writer{},global{},ball{},ark{},pad{},dial{},gamepad{},xbox{},xinputCompatibility{},gameInput{},physical{},tablet{},tabletVolume{};
    bool stage{},center{},indicator{},overview{},top{},custom{},conflict{};
    bool DirectEdges()const noexcept{return stage||center||indicator||overview||top||custom;}
};
inline StartupOptions ParseStartupOptions(std::span<const std::wstring_view> args)noexcept{
    StartupOptions o;
    for(auto arg:args){
        if(arg==L"--native-manual-test")o.manualTest=o.standalone=true;
        else if(arg==L"--standalone-native")o.standalone=true;
        else if(arg==L"--native-stage-edges")o.stage=true;
        else if(arg==L"--native-bottom-center")o.center=true;
        else if(arg==L"--native-indicator")o.indicator=true;
        else if(arg==L"--native-overview-edges"){o.overview=true;o.indicator=true;}
        else if(arg==L"--native-top-edges")o.top=true;
        else if(arg==L"--native-custom-actions")o.custom=true;
        else if(arg==L"--native-global-touch")o.global=true;
        else if(arg==L"--native-ball")o.ball=true;
        else if(arg==L"--native-ark")o.ark=true;
        else if(arg==L"--native-touchpad")o.pad=true;
        else if(arg==L"--native-dial")o.dial=true;
        else if(arg==L"--native-gamepad")o.gamepad=true;
        else if(arg==L"--native-xinput"){o.xbox=true;o.xinputCompatibility=true;}
        else if(arg==L"--native-gameinput"){o.xbox=true;o.gameInput=true;}
        else if(arg==L"--native-physical-keys")o.physical=true;
        else if(arg==L"--native-tablet-buttons")o.tablet=true;
        else if(arg==L"--native-tablet-volume")o.tabletVolume=true;
        else if(arg==L"--native-settings-writer")o.writer=true;
    }
    if(o.standalone){
        // The two input ownership models are mutually exclusive. Privileged
        // volume suppression is intentionally not included in standalone mode.
        o.conflict=o.DirectEdges()||o.tabletVolume;
        if(!o.xinputCompatibility)o.gameInput=true;
        o.writer=o.global=o.ball=o.ark=o.pad=o.dial=o.gamepad=o.xbox=o.physical=o.tablet=true;
    }
    o.conflict|=o.xinputCompatibility&&o.gameInput;
    if(o.manualTest&&args.size()!=1)o.conflict=true;
    return o;
}
inline bool OfferManualInputStart(const StartupOptions& o,bool writerReady,bool notifications,bool blocked,bool relayActive)noexcept{
    return o.standalone&&writerReady&&notifications&&!blocked&&!relayActive;
}
}