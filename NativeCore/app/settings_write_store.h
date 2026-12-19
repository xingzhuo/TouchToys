#pragma once
#include <windows.h>
#include <winrt/Windows.Data.Json.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <cmath>
#include "config_reader.h"
#include "overlay_settings_patch.h"
#include "default_settings.h"
namespace touchtoys::app {
// Sole-writer transaction primitive. Do not use alongside an independent writer;
// the expected snapshot detects stale requests within the owning process.
class SettingsWriteStore {
    using JsonObject=winrt::Windows::Data::Json::JsonObject;
    using JsonValue=winrt::Windows::Data::Json::JsonValue;
    using JsonValueType=winrt::Windows::Data::Json::JsonValueType;
    std::filesystem::path path_;
    static constexpr size_t MaxBytes=8*1024*1024;
    static constexpr size_t MaxRequest=4096;
    static JsonObject Parse(std::string bytes){
        if(bytes.starts_with("\xEF\xBB\xBF"))bytes.erase(0,3);
        JsonObject root{nullptr};
        if(!JsonObject::TryParse(winrt::to_hstring(bytes),root))throw std::runtime_error("Invalid settings JSON");
        return root;
    }
    std::string Read()const{
        std::ifstream file(path_,std::ios::binary);
        if(!file)throw std::runtime_error("Cannot read settings");
        std::string data;char buffer[4096];
        while(file){
            file.read(buffer,sizeof(buffer));const auto n=file.gcount();
            if(n>0)data.append(buffer,size_t(n));
            if(data.size()>MaxBytes)throw std::runtime_error("Settings too large");
        }
        if(!file.eof())throw std::runtime_error("Settings read failed");
        return data;
    }
    bool Replace(const std::string& bytes,bool createOnly=false)const{
        if(bytes.size()>MaxBytes)return false;
        GUID guid{};if(FAILED(CoCreateGuid(&guid)))return false;
        wchar_t id[40]{};if(!StringFromGUID2(guid,id,40))return false;
        auto temporary=path_;temporary+=std::wstring(L".")+id+L".tmp";
        HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        DWORD n{};const bool ok=WriteFile(file,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size()&&FlushFileBuffers(file);
        CloseHandle(file);
        if(ok&&MoveFileExW(temporary.c_str(),path_.c_str(),(createOnly?0:MOVEFILE_REPLACE_EXISTING)|MOVEFILE_WRITE_THROUGH))return true;
        DeleteFileW(temporary.c_str());return false;
    }
public:
    enum class Result {Applied,Stale,Invalid,IoError};
    explicit SettingsWriteStore(std::filesystem::path path):path_(std::move(path)){}
    // Requires cooperating writer lock. Existing nonempty documents are never reset.
    // Only the old, valid empty-object sentinel can be upgraded in native initialization mode.
    bool InitializeMissing(bool nativeDefaults=false)const{
        const auto attrs=GetFileAttributesW(path_.c_str());
        if(attrs!=INVALID_FILE_ATTRIBUTES){
            if(attrs&FILE_ATTRIBUTE_DIRECTORY)return false;
            if(!nativeDefaults)return true;
            const auto expected=Read();
            if(Parse(expected).Size()!=0)return true;
            return Commit(expected,NativeDefaults())==Result::Applied;
        }
        if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
        if(!nativeDefaults)return Replace("{}",true);
        auto raw=NativeDefaults();
        (void)ParseMaterialConfig(Parse(raw));
        return Replace(raw,true);
    }
    std::string Snapshot()const{auto raw=Read();Parse(raw);return raw;}
    Result Commit(std::string_view expected,std::string_view proposed,bool backup=false)const noexcept{
        try{
            if(expected.size()>MaxBytes||proposed.empty()||proposed.size()>MaxBytes)return Result::Invalid;
            auto root=Parse(std::string(proposed));
            (void)ParseMaterialConfig(root);
            const auto current=Read();
            if(current!=expected)return Result::Stale;
            if(backup){
                GUID guid{};if(FAILED(CoCreateGuid(&guid)))return Result::IoError;
                wchar_t id[40]{};if(!StringFromGUID2(guid,id,40))return Result::IoError;
                SYSTEMTIME time{};GetLocalTime(&time);
                wchar_t timestamp[40]{};
                swprintf_s(timestamp,L"%04u%02u%02u-%02u%02u%02u-%03u",unsigned(time.wYear),unsigned(time.wMonth),unsigned(time.wDay),unsigned(time.wHour),unsigned(time.wMinute),unsigned(time.wSecond),unsigned(time.wMilliseconds));
                auto destination=path_.parent_path()/(path_.stem().wstring()+L".before-import-"+timestamp+L"-"+id+L".json");
                if(!CopyFileW(path_.c_str(),destination.c_str(),TRUE))return Result::IoError;
            }
            return Replace(winrt::to_string(root.Stringify()))?Result::Applied:Result::IoError;
        }catch(const winrt::hresult_error&){return Result::Invalid;}
         catch(const std::runtime_error&){return Result::Invalid;}
         catch(...){return Result::IoError;}
    }
    // Bounded v2 request body. Only typed, explicitly supported edits are accepted.
    // No user-controlled path, JSON pointer or arbitrary field names.
    Result Apply(std::string_view expected,std::string_view request)const noexcept{
        try{
            if(expected.size()>MaxBytes||request.empty()||request.size()>MaxRequest)return Result::Invalid;
            JsonObject edit{nullptr};
            if(!JsonObject::TryParse(winrt::to_hstring(request),edit))return Result::Invalid;
            if(edit.GetNamedNumber(L"Version",0)!=2)return Result::Invalid;
            const auto op=edit.GetNamedString(L"Operation",L"");
            const bool position=op==L"BallPosition"||op==L"PadGeometry";
            const bool flag=op==L"BallEnabled"||op==L"PadEnabled"||op==L"GamepadEnabled";
            double x{},y{},width{},height{};bool enabled{};
            if(position){
                if(edit.Size()!=(op==L"PadGeometry"?6u:4u))return Result::Invalid;
                x=edit.GetNamedNumber(L"X",NAN);y=edit.GetNamedNumber(L"Y",NAN);
                if(!std::isfinite(x)||!std::isfinite(y)||std::floor(x)!=x||std::floor(y)!=y||x<LONG_MIN||x>LONG_MAX||y<LONG_MIN||y>LONG_MAX)return Result::Invalid;
                if(op==L"PadGeometry"){
                    width=edit.GetNamedNumber(L"Width",NAN);height=edit.GetNamedNumber(L"Height",NAN);
                    if(!std::isfinite(width)||!std::isfinite(height)||width<180||width>900||height<140||height>700)return Result::Invalid;
                }
            }else if(flag){
                if(edit.Size()!=3)return Result::Invalid;
                auto value=edit.GetNamedValue(L"Enabled",nullptr);
                if(!value||value.ValueType()!=JsonValueType::Boolean)return Result::Invalid;
                enabled=value.GetBoolean();
            }else {
                const auto current=Read();if(current!=expected)return Result::Stale;
                auto root=Parse(current);if(!ExtendedOverlayPatch(root,edit))return Result::Invalid;
                (void)ParseMaterialConfig(root);return Replace(winrt::to_string(root.Stringify()))?Result::Applied:Result::IoError;
            }
            const auto current=Read();
            if(current!=expected)return Result::Stale;
            auto root=Parse(current);
            auto nested=[&](const wchar_t* key){
                auto value=root.GetNamedValue(key,nullptr);
                if(value&&value.ValueType()!=JsonValueType::Object)throw std::runtime_error("Invalid config section");
                if(value)return value.GetObject();
                JsonObject o;root.SetNamedValue(key,o);return o;
            };
            if(op==L"BallPosition"){
                root.SetNamedValue(L"BallX",JsonValue::CreateNumberValue(x));
                root.SetNamedValue(L"BallY",JsonValue::CreateNumberValue(y));
            }else if(op==L"BallEnabled")root.SetNamedValue(L"BallEnabled",JsonValue::CreateBooleanValue(enabled));
            else if(op==L"PadGeometry"){
                auto o=nested(L"VirtualTouchpad");
                o.SetNamedValue(L"X",JsonValue::CreateNumberValue(x));o.SetNamedValue(L"Y",JsonValue::CreateNumberValue(y));
                o.SetNamedValue(L"Width",JsonValue::CreateNumberValue(width));o.SetNamedValue(L"Height",JsonValue::CreateNumberValue(height));
            }else nested(op==L"PadEnabled"?L"VirtualTouchpad":L"Gamepad").SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(enabled));
            (void)ParseMaterialConfig(root);
            auto bytes=winrt::to_string(root.Stringify());
            return Replace(bytes)?Result::Applied:Result::IoError;
        }catch(const winrt::hresult_error&){return Result::Invalid;}
         catch(...){return Result::IoError;}
    }
};
}