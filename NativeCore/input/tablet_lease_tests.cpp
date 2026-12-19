#include <initguid.h>
#include "tablet_volume_client.h"
#include "tablet_device_scan.h"
#include "tablet_lease_lifecycle.h"
#include "tablet_recovery.h"
#include "tablet_lease_status.h"
#include <cstdio>
using namespace touchtoys::input;
struct Device {
    unsigned disable{},enable{},failEnable{};
    bool failDisable{},throwDisable{};
    bool Disable(){++disable;if(throwDisable)throw 1;return !failDisable;}
    bool Enable(){++enable;if(failEnable){--failEnable;return false;}return true;}
};
int main(int argc,char** argv){
    // Deliberate test-only process exit after marking an inherited anonymous
    // event. No HID APIs, elevation, or actual device mutation.
    if(argc==3&&std::string_view(argv[1])=="--test-worker-exit"){
        char* end{};auto value=std::strtoull(argv[2],&end,10);
        if(!value||!end||*end||value>UINTPTR_MAX)return 99;
        TabletMutationIntent mark(reinterpret_cast<HANDLE>(uintptr_t(value)));
        if(!mark.Mark())return 98;
        ExitProcess(77);
    }
    unsigned failed=0,passed=0;
    auto check=[&](bool ok,const char* name){if(ok)++passed;else{++failed;std::printf("FAIL %s\n",name);}};
    TabletDeviceIdentity reader{L"HID\\reader",L"HID\\parent",true,true,false,true,true};
    TabletDeviceIdentity target{L"HID\\volume",L"hid\\PARENT",true,false,true,true,true};
    check(TabletVolumeTargetAllowed(reader,target),"same-parent distinct started HID children");
    auto wrong=target;wrong.parent=L"other";
    check(!TabletVolumeTargetAllowed(reader,wrong),"unrelated consumer rejected");
    wrong=target;wrong.instance=reader.instance;
    check(!TabletVolumeTargetAllowed(reader,wrong),"reader itself rejected");
    wrong=target;wrong.started=false;
    check(!TabletVolumeTargetAllowed(reader,wrong),"already disabled consumer rejected");
    wrong=target;wrong.healthy=false;
    check(!TabletVolumeTargetAllowed(reader,wrong),"unhealthy target rejected");
    wrong=target;wrong.systemControl=true;
    check(!TabletVolumeTargetAllowed(reader,wrong),"system control target rejected");
    wrong=target;wrong.hidClass=false;
    check(!TabletVolumeTargetAllowed(reader,wrong),"non-HID target rejected");
    wrong=target;wrong.parent.clear();
    check(!TabletVolumeTargetAllowed(reader,wrong),"missing parent rejected");
    wrong=target;wrong.consumerControl=false;
    check(!TabletVolumeTargetAllowed(reader,wrong),"nonconsumer target rejected");
    check(TabletDisabledStatus(DN_HAS_PROBLEM,CM_PROB_DISABLED),"verified disabled target status");
    check(!TabletDisabledStatus(DN_STARTED|DN_HAS_PROBLEM,CM_PROB_DISABLED),"started target is not blocked");
    check(!TabletDisabledStatus(DN_HAS_PROBLEM,CM_PROB_FAILED_START)&&!TabletDisabledStatus(0,CM_PROB_DISABLED),"unrelated problem or missing disabled status rejected");
    check(TabletScanReaderAllowed(reader,true)&&!TabletScanReaderAllowed(reader,false)&&!TabletScanReaderAllowed(target,true),"scan reader descriptor and identity required");
    auto duplicate=target;duplicate.instance=L"hid\\VOLUME";
    auto unrelated=target;unrelated.instance=L"HID\\other";unrelated.parent=L"wrong-parent";
    auto second=target;second.instance=L"HID\\volume2";
    auto candidates=TabletScanVolumeCandidates(reader,{reader,target,duplicate,unrelated,second});
    check(candidates.size()==2&&candidates[0].instance==target.instance&&candidates[1].instance==second.instance,"scan lists only distinct same-parent volume children");
    check(TabletScanVolumeCandidates(reader,{reader,unrelated}).empty(),"scan does not substitute unrelated volume device");
    {
        using Action=TabletRecoveryAction;
        TabletValidatedTarget original{target.instance,target.parent};
        auto disabled=target;disabled.started=false;disabled.healthy=false;
        check(DecideTabletRecovery(false,original,disabled,DN_HAS_PROBLEM,CM_PROB_DISABLED)==Action::NoMutation,"no mutation marker never enables");
        check(DecideTabletRecovery(true,original,target,DN_STARTED,0)==Action::AlreadyRestored,"healthy exact target needs no mutation");
        check(DecideTabletRecovery(true,original,disabled,DN_HAS_PROBLEM,CM_PROB_DISABLED)==Action::EnableExact,"marked exact disabled target is recoverable");
        auto unrelatedDevice=disabled;unrelatedDevice.instance=L"other";
        check(DecideTabletRecovery(true,original,unrelatedDevice,DN_HAS_PROBLEM,CM_PROB_DISABLED)==Action::Refuse,"recovery refuses different instance");
        unrelatedDevice=disabled;unrelatedDevice.parent=L"other";
        check(DecideTabletRecovery(true,original,unrelatedDevice,DN_HAS_PROBLEM,CM_PROB_DISABLED)==Action::Refuse,"recovery refuses changed parent");
        unrelatedDevice=disabled;unrelatedDevice.systemControl=true;
        check(DecideTabletRecovery(true,original,unrelatedDevice,DN_HAS_PROBLEM,CM_PROB_DISABLED)==Action::Refuse,"recovery refuses system control");
        check(DecideTabletRecovery(true,original,disabled,DN_HAS_PROBLEM,CM_PROB_FAILED_START)==Action::Refuse,"recovery refuses unrelated problem");
        check(DecideTabletRecovery(true,original,disabled,0,0)==Action::Refuse,"recovery refuses unproven disable");
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        auto event=CreateEventW(&sa,TRUE,FALSE,nullptr);
        TabletMutationIntent intent(event);
        check(event&&intent.Known()&&!intent.Pending(),"anonymous mutation journal begins clear");
        if(event){
            check(intent.Mark()&&intent.Pending()&&intent.Clear()&&!intent.Pending(),"mutation marker persists until explicitly cleared");
            std::wstring path(32768,L'\0');auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
            if(n&&n<path.size()){
                path.resize(n);auto command=TabletQuoteArg(path)+L" --test-worker-exit "+std::to_wstring(reinterpret_cast<uintptr_t>(event));
                STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
                const bool launched=CreateProcessW(path.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)!=FALSE;
                check(launched,"isolated test worker launched");
                if(launched){
                    auto wait=WaitForSingleObject(pi.hProcess,5000);DWORD code{};
                    check(wait==WAIT_OBJECT_0&&GetExitCodeProcess(pi.hProcess,&code)&&code==77&&intent.Pending(),"worker exit retains mutation intent in supervisor");
                    if(wait!=WAIT_OBJECT_0){TerminateProcess(pi.hProcess,97);WaitForSingleObject(pi.hProcess,1000);}
                    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
                }
            }else check(false,"test executable path");
            check(intent.Clear()&&!intent.Pending(),"supervisor clears only after recovery proof");
            CloseHandle(event);
        }
    }
    {
        auto pin=ParseTabletSignerPin(std::wstring(64,L'a'));
        auto upper=ParseTabletSignerPin(std::wstring(64,L'A'));
        auto different=ParseTabletSignerPin(std::wstring(64,L'b'));
        check(pin&&upper&&*pin==*upper&&(*pin)[0]==0xaa,"SHA256 certificate pin parsed");
        check(!ParseTabletSignerPin(L"")&&!ParseTabletSignerPin(std::wstring(63,L'a'))&&!ParseTabletSignerPin(std::wstring(64,L'g')),"absent or malformed signer pin rejected");
        check(TabletSignerAllowed(true,pin,upper)&&!TabletSignerAllowed(false,pin,upper)&&!TabletSignerAllowed(true,different,pin)&&!TabletSignerAllowed(true,pin,{})&&!TabletSignerAllowed(true,{},pin),"trust and exact signer pin both required");
        check(TabletPathUnder(L"\\\\?\\C:\\Program Files\\TouchToys\\helper.exe",L"\\\\?\\c:\\program files"),"protected path case-insensitive child");
        check(!TabletPathUnder(L"\\\\?\\C:\\Program FilesFake\\helper.exe",L"\\\\?\\C:\\Program Files")&&!TabletPathUnder(L"\\\\?\\C:\\Program Files",L"\\\\?\\C:\\Program Files"),"protected path boundary cannot match prefix");
        const std::wstring programFiles=L"\\\\?\\C:\\Program Files";
        const std::wstring packageRoot=programFiles+L"\\WindowsApps\\8CA9F71E.TouchToys_0.8.54.1_x64__pjecw6hemym0y";
        check(TabletPackagePathAllowed(packageRoot+L"\\TouchToysCore.exe",packageRoot,programFiles),"MSIX sibling is inside OS-resolved package root");
        check(!TabletPackagePathAllowed(programFiles+L"\\WindowsAppsFake\\TouchToysCore.exe",packageRoot,programFiles),"MSIX path prefix collision rejected");
        check(!TabletPackagePathAllowed(packageRoot,packageRoot,programFiles),"MSIX package directory itself is not a sibling image");
        check(!TabletPackagePathAllowed(packageRoot+L"\\TouchToysCore.exe",programFiles,programFiles),"MSIX package root cannot equal Program Files");
        check(!TabletPackagePathAllowed(packageRoot+L"\\TouchToysCore.exe",L"\\\\?\\D:\\UserWritable\\Package",programFiles),"package root outside Program Files rejected");
        std::wstring path(32768,L'\0');auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
        if(n&&n<path.size()){
            path.resize(n);TabletTrustedImage image(path);
            check(!image.Verify(path,GetCurrentProcess()),"uninstalled development image cannot pass privileged trust");
        }else check(false,"test binary path");
    }
    using Result=TabletLeaseOutcome;
    {
        Device d;TabletLeaseLifecycle l(100);
        check(l.Step(d,150,true,true,false,false,true)==Result::Running&&d.disable==0,"ready without pause is inert");
        check(l.Step(d,200,true,true,false,true,true)==Result::Running&&d.disable==1&&l.Attempted(),"pause disables selected device once");
        check(l.Step(d,250,true,true,false,true,true)==Result::Running&&d.disable==1,"repeated pause idempotent");
        check(l.Step(d,300,true,true,false,false,true)==Result::Running&&d.enable==1&&!l.Attempted(),"release restores");
        check(l.Step(d,400,true,true,false,true,true)==Result::Running&&d.disable==2,"new pause");
        check(l.Step(d,450,false,true,true,true,true)==Result::Restored&&d.enable==2,"explicit stop restores");
        check(l.Step(d,500,true,true,false,true,true)==Result::Restored&&d.disable==2,"terminal lease cannot rearm");
    }
    for(unsigned reason=0;reason<4;++reason){
        Device d;TabletLeaseLifecycle l(100);
        l.Step(d,200,true,true,false,true,true);
        auto result=l.Step(d,reason==0?5201:reason==3?99:300,false,reason!=1,false,true,reason!=2);
        check(result==Result::Restored&&d.enable==1&&!l.Attempted(),"watchdog/owner/desktop/clock loss restores");
    }
    {
        Device d;d.failDisable=true;d.failEnable=2;TabletLeaseLifecycle l(100);
        check(l.Step(d,200,true,true,false,true,true)==Result::Failed&&d.enable==3&&!l.Attempted(),"partial disable rolls back with retries");
        check(l.Step(d,300,true,true,false,true,true)==Result::Failed&&d.disable==1,"failed lease remains terminal");
    }
    {
        Device d;d.throwDisable=true;d.failEnable=3;TabletLeaseLifecycle l(100);
        check(l.Step(d,200,true,true,false,true,true)==Result::RestoreFailed&&d.enable==3&&l.Attempted(),"restore failure not reported as success");
        check(l.Finish(d)==Result::RestoreFailed&&d.enable==3,"restore failure remains explicit");
    }
    {
        TabletVolumeSignals commands;TabletLeaseStatusEvents client,helper;
        check(commands.Open()&&ValidTabletLeaseToken(commands.Token()),"unique native lease commands");
        check(client.Open(commands.Token(),true)&&helper.Open(commands.Token(),false),"isolated native status handshake");
        check(!client.Ready()&&!client.Restored(),"no implicit readiness or restoration");
        helper.Set(TabletLeaseStatus::Ready);check(client.Ready(),"ready acknowledgment");
        helper.Set(TabletLeaseStatus::Blocked);check(client.Is(TabletLeaseStatus::Blocked),"blocked acknowledgment");
        helper.Set(TabletLeaseStatus::Ready,false);helper.Set(TabletLeaseStatus::Blocked,false);helper.Set(TabletLeaseStatus::Restored);
        check(!client.Ready()&&client.Restored(),"explicit restoration acknowledgment");
        helper.Set(TabletLeaseStatus::RestoreFailed);check(!client.Restored(),"restore failure dominates restored");
        check(!ValidTabletLeaseToken(L"../../bad"),"malformed token rejected");
        check(helper.Close()&&client.Close()&&commands.Close()&&commands.Close(),"lease event resources closed explicitly and idempotently");
        TabletLeaseStatusEvents unopened;check(!unopened.Is(TabletLeaseStatus::Ready)&&!unopened.Healthy()&&!unopened.Close(),"missing status handle remains sticky failure");
    }
    {
        const std::wstring token(32,L'a'),argreader=L"\\\\?\\HID#argreader with space\\",argtarget=L"HID\\consumer&col02";
        const auto command=L"helper.exe "+TabletLeaseArguments(token,42,1234567,argreader,argtarget);
        int count{};auto args=CommandLineToArgvW(command.c_str(),&count);
        check(args&&count==6&&args[1]==token&&std::wstring_view(args[2])==L"42"&&std::wstring_view(args[3])==L"1234567"&&args[4]==argreader&&args[5]==argtarget,"native launch argument roundtrip");
        if(args)LocalFree(args);
        const auto escaped=L"helper.exe "+TabletQuoteArg(L"a\"b\\");
        args=CommandLineToArgvW(escaped.c_str(),&count);
        check(args&&count==2&&std::wstring_view(args[1])==L"a\"b\\","native quote escapes embedded quotes and trailing slash");
        if(args)LocalFree(args);
        using State=TabletClientState;
        check(TabletClientStatus(true,false,false,false,false,false,false,false)==State::Starting,"helper waits for ready");
        check(TabletClientStatus(true,false,false,true,true,false,false,false)==State::Blocked,"helper blocked acknowledgment");
        check(TabletClientStatus(true,true,false,false,false,true,false,false)==State::Stopping,"ack still waits for exit");
        check(TabletClientStatus(true,true,true,false,false,true,false,false)==State::Restored,"acknowledged clean exit");
        check(TabletClientStatus(true,true,true,false,false,false,false,false)==State::RestoreUnknown,"unacknowledged exit never success");
        check(TabletClientStatus(true,true,true,false,false,true,false,true)==State::RestoreUnknown,"restore failure dominates final ack");
        check(TabletClientStatus(true,true,true,false,false,true,true,false)==State::Failed,"operation failed but rollback acknowledged");
        TabletVolumeClient client;
        check(!client.Launch(nullptr,L"",L"",false)&&client.State()==State::Idle,"explicit approval required without device calls");
    }
    std::printf("%u passed, %u failed (no device calls)\n",passed,failed);
    return failed?1:0;
}
