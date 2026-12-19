#include "supervised_feature_host.h"
#include "restricted_child.h"
#include <cstdio>
#include <thread>
#include <stdexcept>
namespace {
using namespace touchtoys::app;
void Check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
std::wstring Executable(){
    std::wstring path(32768,L'\0');
    const auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    Check(n&&n<path.size(),"self image");path.resize(n);return path;
}
int Child(int argc,wchar_t** argv){
    if(argc!=7)return 2;
    const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
    const auto h=ParseLifecycle(args);
    if(!h.Valid()||!SameOwnerUserSession(h.owner))return 2;
    const std::wstring_view mode=argv[6];
    if(mode!=L"normal"&&mode!=L"delayed"&&mode!=L"timeout"&&mode!=L"abandoned")return 2;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    AsyncDrain drain;
    if(mode==L"abandoned"){auto ticket=drain.Admit();}
    std::thread worker;
    if(mode==L"delayed"||mode==L"timeout"){
        auto ticket=drain.Admit();if(!ticket)return 5;
        worker=std::thread([ticket=std::move(ticket),h,mode]()mutable{
            HANDLE signals[]{h.owner,h.stop};
            if(WaitForMultipleObjects(2,signals,FALSE,5000)==WAIT_OBJECT_0+1){
                Sleep(mode==L"timeout"?250:20);ticket.Complete();
            }
        });
    }
    const auto result=RunNonActivatingFeatureHost(h,drain,mode==L"timeout"?50:2000);
    if(worker.joinable())worker.join();
    winrt::uninit_apartment();
    return result;
}
void Cycle(std::wstring_view mode,bool expectedClean,bool earlyStop=false){
    RestrictedChild child;
    Check(child.Start(Executable(),L"--child",mode),"launch fixture");
    if(!earlyStop)Check(WaitForSingleObject(child.ReadyEvent(),5000)==WAIT_OBJECT_0,"ready fixture");
    Check(child.RequestStop(),"stop fixture");
    Check(WaitForSingleObject(child.Process(),5000)==WAIT_OBJECT_0,"exit fixture");
    DWORD code{};bool clean{};
    Check(child.Reap(clean,&code)&&clean==expectedClean&&code==(expectedClean?0UL:4UL),"clean ack and exit");
}
int SelfTest(){
    for(unsigned i=0;i<8;++i)Cycle(L"normal",true);
    Cycle(L"normal",true,true);Cycle(L"delayed",true);Cycle(L"timeout",false);Cycle(L"abandoned",false);
    // Owner loss independently of stop: a separate fixture serves as owner.
    RestrictedChild owner,dependent;
    Check(owner.Start(Executable(),L"--child",L"normal")&&WaitForSingleObject(owner.ReadyEvent(),5000)==WAIT_OBJECT_0,"owner ready");
    Check(dependent.Start(Executable(),L"--child",L"normal",owner.Process())&&WaitForSingleObject(dependent.ReadyEvent(),5000)==WAIT_OBJECT_0,"dependent ready");
    Check(owner.RequestStop()&&WaitForSingleObject(owner.Process(),5000)==WAIT_OBJECT_0,"owner exited");
    Check(WaitForSingleObject(dependent.Process(),5000)==WAIT_OBJECT_0,"dependent exited");
    bool clean{};DWORD code{};Check(dependent.Reap(clean,&code)&&!clean&&code==9,"owner death no ACK");
    Check(owner.Reap(clean)&&clean,"owner clean");
    std::puts("FEATURE_HOST_OK cycles=12 owner_exit=1 timeout=1 abandoned=1");return 0;
}
}
int wmain(int argc,wchar_t** argv){
    try{
        if(argc>=2&&std::wstring_view(argv[1])==L"--child")return Child(argc,argv);
        if(argc==2&&std::wstring_view(argv[1])==L"--self-test")return SelfTest();
        return 2;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 5;}
}