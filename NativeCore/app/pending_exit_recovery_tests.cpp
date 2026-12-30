#include "pending_exit_recovery.h"
#include "supervisor_pending_exit.h"
#include <iostream>
#include <fstream>
using namespace touchtoys::app;
int wmain(int argc,wchar_t** argv){
    if(argc==3&&std::wstring_view(argv[1])==L"--write-fixture"){SupervisorPendingExit pending(argv[2]);return pending.Begin()?0:1;}
    if(!RecoveryProcessesAbsent()){
        std::cout<<"SKIP: a TouchToys/Core process is active; rerun after normal application exit.\n";
        return 77;
    }
    int failures=0;
    auto check=[&](bool ok,const char* what){std::cout<<(ok?"PASS ":"FAIL ")<<what<<"\n";if(!ok)++failures;};
    const std::string good="TouchToys supervised feature exit unconfirmed v2\npredecessorPid=14236\npredecessorCreated=134415440510122443\nwriterPid=3136\nwriterCreated=134415454368212875\nsession=1\nrecorded=134415454369911926\n";
    RecoveryRecord r{};
    check(ParseRecoveryRecord(good,r)&&r.recorded==134415454369911926ULL,"SURFACEX v2");
    check(!ParseRecoveryRecord("TouchToys supervised feature exit unconfirmed v1\n",r),"legacy v1 not parsed as v2");
    check(!ParseRecoveryRecord(good+"extra",r),"trailing data blocked");
    check(!ParseRecoveryRecord(good.substr(0,good.size()-1),r),"truncated record blocked");
    auto bad=good;bad.replace(bad.find("14236"),5,"0");
    check(!ParseRecoveryRecord(bad,r),"zero pid blocked");
    bad=good;bad.replace(bad.find("134415454369911926"),18,"1");
    check(!ParseRecoveryRecord(bad,r),"invalid timestamp order blocked");
    FILETIME creation{},exit{},kernel{},user{};
    check(GetProcessTimes(GetCurrentProcess(),&creation,&exit,&kernel,&user)&&!RecoveryIdentityGone(GetCurrentProcessId(),RecoveryTicks(creation)),"live exact identity blocked");
    check(RecoveryIdentityGone(GetCurrentProcessId(),RecoveryTicks(creation)-1),"PID reuse distinguished");
    const auto dir=std::filesystem::temp_directory_path()/(L"TouchToys-recovery-fixture-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    std::filesystem::create_directory(dir);
    const auto marker=dir/L"pending.v1";
    auto write=[&](const std::string& value){std::ofstream f(marker,std::ios::binary);f<<value;};
    auto fixture=good;
    fixture.replace(fixture.find("14236"),5,std::to_string(GetCurrentProcessId()));
    fixture.replace(fixture.find("writerPid=3136"),14,"writerPid="+std::to_string(GetCurrentProcessId()));
    write(fixture);
    check(InspectPendingRecord(marker,false)==PendingRecovery::Ready&&std::filesystem::exists(marker),"same-session preflight preserves record");
    auto live=fixture;
    live.replace(live.find("134415440510122443"),18,std::to_string(RecoveryTicks(creation)));
    live.replace(live.find("134415454369911926"),18,std::to_string(RecoveryTicks(creation)+10000000ULL));
    write(live);
    check(InspectPendingRecord(marker,true)==PendingRecovery::OwnerPresent&&std::filesystem::exists(marker),"exact live predecessor blocks archive");
    write(fixture);
    const auto archive=marker.wstring()+L".recovered-134415454369911926";
    {std::ofstream f(archive);f<<"existing";}
    check(InspectPendingRecord(marker,true)==PendingRecovery::ArchiveFailed&&std::filesystem::exists(marker),"archive collision preserves marker");
    std::filesystem::remove(archive);
    {RecoveryHandle held(CreateFileW(marker.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr));
     check(bool(held)&&InspectPendingRecord(marker,true)==PendingRecovery::OwnerPresent,"locked marker blocked");}
    check(InspectPendingRecord(marker,true)==PendingRecovery::Recovered&&!std::filesystem::exists(marker)&&std::filesystem::exists(archive),"same-session verified fixture archived");
    {std::ifstream f(archive,std::ios::binary);std::string value((std::istreambuf_iterator<char>(f)),{});check(value==fixture,"archive exact bytes");}
    write("malformed");
    check(InspectPendingRecord(marker,true)==PendingRecovery::InvalidRecord&&std::filesystem::exists(marker),"malformed file preserved");
    const auto appDir=dir/L"TouchAssistant";
    std::filesystem::create_directory(appDir);
    const auto actualMarker=dir/L"TouchToys.supervisor-pending-exit.v1";
    check(!NeedsFeatureAdmissionRecovery(dir),"clean cold startup stays ordinary route");
    check(RecoverAtFeatureAdmission(dir,false)==PendingRecovery::NoRecord,"clean admission without marker");
    const auto restore=appDir/L"taskbar-restore.txt";
    {std::ofstream f(restore);f<<"0";}
    check(NeedsFeatureAdmissionRecovery(dir),"ordinary journal needs cold recovery route");
    check(RecoverAtFeatureAdmission(dir,false)==PendingRecovery::Ready,"ordinary crash journal discovered without handoff marker");
    check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::RestorePending,"unrestored ordinary journal blocks feature admission");
    {std::ofstream f(actualMarker,std::ios::binary);f<<fixture;}
    check(RecoverAtFeatureAdmission(dir,false)==PendingRecovery::Ready,"stale marker preflight with restore journal");
    check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::RestorePending&&std::filesystem::exists(actualMarker),"unrestored journal preserves marker");
    std::filesystem::remove(restore);
    {std::ofstream f(appDir/L"side-edge-restore.json");f<<"{}";}
    check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::Recovered&&!std::filesystem::exists(actualMarker),"same-session feature admission archives after restore readback");
    check(!NeedsFeatureAdmissionRecovery(dir),"verified empty side-edge ledger does not divert normal startup");
    check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::NoRecord,"repeated clean admission");
    {std::ofstream f(actualMarker,std::ios::binary);f<<"TouchToys supervised feature exit unconfirmed v1\n";}
    check(RecoverAtFeatureAdmission(dir,false)==PendingRecovery::Ready,"exact legacy v1 recognized under exclusive admission");
    check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::Recovered&&!std::filesystem::exists(actualMarker),"legacy v1 archived without fabricated ACK");
    wchar_t image[32768]{};
    const auto count=GetModuleFileNameW(nullptr,image,_countof(image));
    std::wstring command=L"\""+std::wstring(image)+L"\" --write-fixture \""+actualMarker.wstring()+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    const bool launched=count&&count<_countof(image)&&CreateProcessW(image,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi);
    check(launched,"actual same-session marker writer launched");
    if(launched){
        RecoveryHandle child(pi.hProcess),thread(pi.hThread);DWORD code{};
        const bool exited=WaitForSingleObject(child.h,10000)==WAIT_OBJECT_0&&GetExitCodeProcess(child.h,&code)&&code==0;
        check(exited&&std::filesystem::exists(actualMarker),"actual writer exited leaving durable record");
        if(exited)check(RecoverAtFeatureAdmission(dir,true)==PendingRecovery::Recovered&&!std::filesystem::exists(actualMarker),"actual same-session exited writer recovered");
    }
    std::filesystem::remove_all(dir);
    std::cout<<"failures="<<failures<<"\n";return failures?1:0;
}