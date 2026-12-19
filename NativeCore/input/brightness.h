#pragma once
#include <windows.h>
#include <wbemidl.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <wrl/client.h>
#include <oleauto.h>
#include <algorithm>
#include <optional>
#include <vector>
namespace touchtoys::input {
inline bool BrightnessKey(WORD k) noexcept {return k==0x100 || k==0x101;}
template<class Read,class Write> bool ApplyBrightness(const std::vector<WORD>& keys,Read read,Write write) {
    bool ok=true;
    std::optional<int> value;
    for(WORD k:{WORD(0x100),WORD(0x101)}) {
        if(std::find(keys.begin(),keys.end(),k)==keys.end()) continue;
        if(!value) value=read().value_or(50);
        const int next=std::clamp(*value+(k==0x100?10:-10),0,100);
        if(write(next)) value=next; else ok=false;
    }
    return ok;
}
namespace brightness_detail {
using Microsoft::WRL::ComPtr;
struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* s):value(SysAllocString(s)) {}
    ~Bstr(){SysFreeString(value);}
    Bstr(const Bstr&)=delete;
    operator BSTR() const noexcept {return value;}
};
struct Var {
    VARIANT value{};
    Var(){VariantInit(&value);}
    ~Var(){VariantClear(&value);}
    Var(const Var&)=delete;
};
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(hr)) CoUninitialize();}
    bool Valid() const noexcept {return SUCCEEDED(hr)||hr==RPC_E_CHANGED_MODE;}
};
class Wmi {
    Apartment apartment_;
    ComPtr<IWbemServices> service_;
public:
    bool Open() {
        if(!apartment_.Valid()) return false;
        ComPtr<IWbemLocator> locator;
        if(FAILED(CoCreateInstance(CLSID_WbemLocator,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&locator)))) return false;
        Bstr ns(L"ROOT\\WMI");
        if(!ns.value || FAILED(locator->ConnectServer(ns,nullptr,nullptr,nullptr,WBEM_FLAG_CONNECT_USE_MAX_WAIT,nullptr,nullptr,&service_))) return false;
        return SUCCEEDED(CoSetProxyBlanket(service_.Get(),RPC_C_AUTHN_WINNT,RPC_C_AUTHZ_NONE,nullptr,
            RPC_C_AUTHN_LEVEL_CALL,RPC_C_IMP_LEVEL_IMPERSONATE,nullptr,EOAC_NONE));
    }
    ComPtr<IEnumWbemClassObject> Query(const wchar_t* sql) {
        ComPtr<IEnumWbemClassObject> result;
        Bstr language(L"WQL"),query(sql);
        if(service_ && language.value && query.value)
            service_->ExecQuery(language,query,WBEM_FLAG_FORWARD_ONLY|WBEM_FLAG_RETURN_IMMEDIATELY,nullptr,&result);
        return result;
    }
    static ComPtr<IWbemClassObject> Next(IEnumWbemClassObject* e) {
        ComPtr<IWbemClassObject> row;ULONG n{};
        if(e && SUCCEEDED(e->Next(1000,1,&row,&n)) && n==1) return row;
        return {};
    }
    std::optional<int> Read() {
        auto rows=Query(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=True");
        auto row=Next(rows.Get());Var v;
        if(!row || FAILED(row->Get(L"CurrentBrightness",0,&v.value,nullptr,nullptr))) return {};
        if(v.value.vt==VT_UI1 && v.value.bVal<=100) return v.value.bVal;
        if(v.value.vt==VT_I4 && v.value.lVal>=0 && v.value.lVal<=100) return int(v.value.lVal);
        return {};
    }
    template<class Guard> bool Write(int level,Guard guard) {
        if(!service_) return false;
        Bstr cls(L"WmiMonitorBrightnessMethods"),method(L"WmiSetBrightness");
        ComPtr<IWbemClassObject> definition,signature;
        if(FAILED(service_->GetObject(cls,0,nullptr,&definition,nullptr)) ||
           FAILED(definition->GetMethod(method,0,&signature,nullptr)) || !signature) return false;
        auto rows=Query(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=True");
        bool found=false,ok=true;
        while(guard()) {
            auto row=Next(rows.Get());if(!row) break;
            if(!guard()) return false;
            found=true;
            Var path,timeout,brightness;
            ComPtr<IWbemClassObject> args,result;
            timeout.value.vt=VT_I4;timeout.value.lVal=0;
            brightness.value.vt=VT_UI1;brightness.value.bVal=static_cast<BYTE>(std::clamp(level,0,100));
            if(FAILED(row->Get(L"__PATH",0,&path.value,nullptr,nullptr)) || path.value.vt!=VT_BSTR ||
               FAILED(signature->SpawnInstance(0,&args)) ||
               FAILED(args->Put(L"Timeout",0,&timeout.value,0)) ||
               FAILED(args->Put(L"Brightness",0,&brightness.value,0)) ||
               !guard() || FAILED(service_->ExecMethod(path.value.bstrVal,method,0,nullptr,args.Get(),&result,nullptr)) || !result) {
                ok=false;continue;
            }
            Var returned;
            if(FAILED(result->Get(L"ReturnValue",0,&returned.value,nullptr,nullptr)) ||
               !((returned.value.vt==VT_I4 && returned.value.lVal==0) ||
                 (returned.value.vt==VT_UI4 && returned.value.ulVal==0))) ok=false;
        }
        return found&&ok;
    }
};
}
// Demand-scoped DDC/CI fallback for the primary display; never simulate brightness.
class DisplayBrightness {
    brightness_detail::Wmi wmi_;
    HMODULE dll_{};
    std::vector<PHYSICAL_MONITOR> monitors_;
    decltype(&GetMonitorBrightness) read_{};
    decltype(&SetMonitorBrightness) write_{};
    decltype(&DestroyPhysicalMonitors) destroy_{};
    decltype(&GetVCPFeatureAndVCPFeatureReply) vcpRead_{};
    decltype(&SetVCPFeature) vcpWrite_{};
    bool wmiActive_{};
public:
    DisplayBrightness()=default;
    DisplayBrightness(const DisplayBrightness&)=delete;
    DisplayBrightness& operator=(const DisplayBrightness&)=delete;
    ~DisplayBrightness(){if(destroy_&&!monitors_.empty())destroy_(static_cast<DWORD>(monitors_.size()),monitors_.data());if(dll_)FreeLibrary(dll_);}
    bool Open(){
        if(wmi_.Open()&&wmi_.Read()){wmiActive_=true;return true;}
        return OpenDdc();
    }
    bool OpenDdc(){
        if(dll_)return !monitors_.empty();
        dll_=LoadLibraryExW(L"dxva2.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!dll_)return false;
        auto count=reinterpret_cast<decltype(&GetNumberOfPhysicalMonitorsFromHMONITOR)>(GetProcAddress(dll_,"GetNumberOfPhysicalMonitorsFromHMONITOR"));
        auto get=reinterpret_cast<decltype(&GetPhysicalMonitorsFromHMONITOR)>(GetProcAddress(dll_,"GetPhysicalMonitorsFromHMONITOR"));
        read_=reinterpret_cast<decltype(read_)>(GetProcAddress(dll_,"GetMonitorBrightness"));
        write_=reinterpret_cast<decltype(write_)>(GetProcAddress(dll_,"SetMonitorBrightness"));
        destroy_=reinterpret_cast<decltype(destroy_)>(GetProcAddress(dll_,"DestroyPhysicalMonitors"));
        vcpRead_=reinterpret_cast<decltype(vcpRead_)>(GetProcAddress(dll_,"GetVCPFeatureAndVCPFeatureReply"));
        vcpWrite_=reinterpret_cast<decltype(vcpWrite_)>(GetProcAddress(dll_,"SetVCPFeature"));
        if(!count||!get||!read_||!write_||!destroy_)return false;
        auto monitor=MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY);DWORD n{};
        if(!count(monitor,&n)||n==0||n>32)return false;
        monitors_.resize(n);if(!get(monitor,n,monitors_.data())){monitors_.clear();return false;}
        return Read().has_value();
    }
    std::optional<int> Read(){
        if(wmiActive_)return wmi_.Read();
        for(auto& m:monitors_){
            DWORD lo{},v{},hi{};MC_VCP_CODE_TYPE type{};
            if(read_(m.hPhysicalMonitor,&lo,&v,&hi)&&hi>lo&&v>=lo&&v<=hi)return int((100ull*(v-lo)+(hi-lo)/2)/(hi-lo));
            if(vcpRead_&&vcpRead_(m.hPhysicalMonitor,0x10,&type,&v,&hi)&&hi&&v<=hi)return int((100ull*v+hi/2)/hi);
        }
        return {};
    }
    template<class Guard> bool Write(int level,Guard guard){
        if(wmiActive_){if(wmi_.Write(level,guard))return true;if(!guard())return false;wmiActive_=false;if(!OpenDdc())return false;}
        for(auto& m:monitors_){
            if(!guard())return false;
            DWORD lo{},v{},hi{};MC_VCP_CODE_TYPE type{};
            if(read_(m.hPhysicalMonitor,&lo,&v,&hi)&&hi>lo&&guard()&&write_(m.hPhysicalMonitor,lo+DWORD((static_cast<unsigned long long>(hi-lo)*std::clamp(level,0,100)+50)/100)))return true;
            if(!guard())return false;
            if(vcpRead_&&vcpWrite_&&vcpRead_(m.hPhysicalMonitor,0x10,&type,&v,&hi)&&hi&&v<=hi&&guard()&&vcpWrite_(m.hPhysicalMonitor,0x10,DWORD((static_cast<unsigned long long>(hi)*std::clamp(level,0,100)+50)/100)))return true;
        }
        return false;
    }
};
template<class Guard> bool ExecuteBrightness(const std::vector<WORD>& keys,Guard guard) {
    if(std::none_of(keys.begin(),keys.end(),BrightnessKey)) return true;
    DisplayBrightness wmi;
    if(!guard() || !wmi.Open() || !guard()) return false;
    return ApplyBrightness(keys,[&]{return wmi.Read();},[&](int v){return guard() && wmi.Write(v,guard);});
}
inline bool ExecuteBrightness(const std::vector<WORD>& keys) {
    return ExecuteBrightness(keys,[]{return true;});
}
}
