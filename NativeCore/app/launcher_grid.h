#pragma once
#include "center_launchers.h"
#include "center_controls.h"
#include "launcher_identity.h"
#include "media_artwork.h"
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include "tablet_job_thread.h"
#include <array>
#include <utility>
namespace touchtoys::app {
inline constexpr size_t LauncherPageSize=10,LauncherColumns=5;
inline size_t LauncherPageCount(size_t count)noexcept{return count?1+(count-1)/LauncherPageSize:1;}
inline size_t LauncherClampPage(size_t page,size_t count)noexcept{return (std::min)(page,LauncherPageCount(count)-1);}
inline std::optional<size_t> LauncherSlot(size_t page,size_t slot,size_t count)noexcept{
    if(slot>=LauncherPageSize||page>=LauncherPageCount(count))return {};
    const auto index=page*LauncherPageSize+slot;
    return index<count?std::optional<size_t>(index):std::nullopt;
}
inline bool LocalIconPath(std::wstring_view path,std::wstring_view ext)noexcept{
    if(path.size()<4||path.size()>32767||path[1]!=L':'||path[2]!=L'\\'||path.find(L':',2)!=path.npos||path.find(L'/')!=path.npos)return false;
    auto drive=path[0];if(!((drive>=L'A'&&drive<=L'Z')||(drive>=L'a'&&drive<=L'z')))return false;
    if(path.size()<=ext.size()||CompareStringOrdinal(path.data()+path.size()-ext.size(),int(ext.size()),ext.data(),int(ext.size()),TRUE)!=CSTR_EQUAL)return false;
    for(auto c:path)if(c<32||c==127||c==L'*'||c==L'?'||c==L'"')return false;
    for(size_t start=3;start<path.size();){
        auto end=path.find(L'\\',start);if(end==path.npos)end=path.size();
        auto part=path.substr(start,end-start);
        if(part.empty()||part==L"."||part==L".."||part.back()==L'.'||part.back()==L' ')return false;
        start=end+1;
    }
    return true;
}
inline bool FixedIconFile(const std::wstring& path,std::wstring_view ext){
    if(!LocalIconPath(path,ext)||GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED)return false;
    for(size_t end=3;end<path.size();){
        end=path.find(L'\\',end);if(end==path.npos)break;
        auto attributes=GetFileAttributesW(path.substr(0,end).c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        ++end;
    }
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES&&!(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}
// Shared by the UI and all icon-worker generations, including discarded
// results. Failed release remains sticky even after the wrapper is gone.
struct LauncherResourceLedger {
    std::atomic_uint32_t outstanding{};
    std::atomic_bool fault{};
    void Acquired()noexcept{outstanding.fetch_add(1);}
    void Released(bool ok)noexcept{if(ok)outstanding.fetch_sub(1);else fault.store(true);}
    bool Confirmed()const noexcept{return !fault.load()&&outstanding.load()==0;}
};
using LauncherLedger=std::shared_ptr<LauncherResourceLedger>;
template<class Handle,auto Release>
struct LauncherOwnedResource {
    Handle value{};
    LauncherLedger ledger;
    LauncherOwnedResource()=default;
    explicit LauncherOwnedResource(Handle h,LauncherLedger tracking={}):value(h),ledger(std::move(tracking)){
        if(value&&ledger)ledger->Acquired();
    }
    LauncherOwnedResource(const LauncherOwnedResource&)=delete;
    LauncherOwnedResource& operator=(const LauncherOwnedResource&)=delete;
    LauncherOwnedResource(LauncherOwnedResource&& other)noexcept:
        value(std::exchange(other.value,nullptr)),ledger(std::move(other.ledger)){}
    LauncherOwnedResource& operator=(LauncherOwnedResource&& other)noexcept{
        if(this!=&other){Reset();value=std::exchange(other.value,nullptr);ledger=std::move(other.ledger);}return *this;
    }
    void Reset()noexcept{
        if(value){const bool ok=Release(std::exchange(value,nullptr))!=FALSE;if(ledger)ledger->Released(ok);}
        ledger.reset();
    }
    ~LauncherOwnedResource(){Reset();}
};
using LauncherIcon=LauncherOwnedResource<HICON,DestroyIcon>;
using LauncherBitmap=LauncherOwnedResource<HBITMAP,DeleteObject>;
using LauncherFont=LauncherOwnedResource<HFONT,DeleteObject>;
using LauncherDC=LauncherOwnedResource<HDC,DeleteDC>;
using LauncherFile=LauncherOwnedResource<HANDLE,CloseHandle>;
inline bool LauncherImagePath(std::wstring_view path)noexcept{
    for(auto ext:{L".png",L".jpg",L".jpeg",L".bmp"})if(LocalIconPath(path,ext))return true;
    return false;
}
inline std::wstring LauncherAppsFolderTarget(std::wstring_view target){
    auto id=LauncherIdentity(target);
    if(!AppIdValid(id)||(id==target&&id.find(L'!')==id.npos))return {};
    return std::wstring(AppsFolderPrefix)+std::wstring(id);
}
inline std::wstring LauncherFallbackGlyph(const CenterLauncher& entry){
    return !entry.iconGlyph.empty()?entry.iconGlyph:entry.action.kind==input::CustomKind::Shortcut?L"\uE765":L"\uE71D";
}
inline LauncherIcon IconFromPixels(const ArtworkPixels& pixels,const LauncherLedger& ledger={}){
    if(!pixels.Valid())return {};
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=LONG(pixels.w);info.bmiHeader.biHeight=-LONG(pixels.h);
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* data{};
    LauncherBitmap color(CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&data,nullptr,0),ledger);
    if(!color.value||!data)return {};
    auto out=static_cast<BYTE*>(data);
    for(size_t i=0;i<pixels.bgra.size();i+=4){
        const auto alpha=pixels.bgra[i+3];
        for(size_t j=0;j<3;++j)out[i+j]=BYTE((unsigned(pixels.bgra[i+j])*alpha+127u)/255u);
        out[i+3]=alpha;
    }
    const size_t stride=((pixels.w+15)/16)*2;
    std::vector<BYTE> mask(stride*pixels.h,0);
    for(UINT y=0;y<pixels.h;++y)for(UINT x=0;x<pixels.w;++x)
        if(!pixels.bgra[(size_t(y)*pixels.w+x)*4+3])mask[size_t(y)*stride+x/8]|=BYTE(0x80u>>(x%8));
    LauncherBitmap mono(CreateBitmap(int(pixels.w),int(pixels.h),1,1,mask.data()),ledger);
    if(!mono.value)return {};
    ICONINFO iconInfo{};iconInfo.fIcon=TRUE;iconInfo.hbmColor=color.value;iconInfo.hbmMask=mono.value;
    return LauncherIcon(CreateIconIndirect(&iconInfo),ledger);
}
inline LauncherIcon ImageFileIcon(const std::wstring& path,const LauncherLedger& ledger={}){
    if(!LauncherImagePath(path))return {};
    auto ext=path.substr(path.find_last_of(L'.'));
    if(!FixedIconFile(path,ext))return {};
    const auto raw=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(raw==INVALID_HANDLE_VALUE)return {};
    LauncherFile file(raw,ledger);
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};
    if(!GetFileInformationByHandle(file.value,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
       !GetFileSizeEx(file.value,&size)||size.QuadPart<=0||uint64_t(size.QuadPart)>MaxArtworkBytes)return {};
    std::vector<BYTE> bytes(size_t(size.QuadPart));DWORD read{};
    if(!ReadFile(file.value,bytes.data(),DWORD(bytes.size()),&read,nullptr)||read!=bytes.size())return {};
    return IconFromPixels(DecodeArtwork(bytes,false),ledger);
}
inline LauncherIcon ResourceIcon(const std::wstring& path,int index=0,const LauncherLedger& ledger={}){
    if(FixedIconFile(path,L".ico")){
        if(index!=0)return {};
        return LauncherIcon(static_cast<HICON>(LoadImageW(nullptr,path.c_str(),IMAGE_ICON,32,32,LR_LOADFROMFILE)),ledger);
    }
    if(!FixedIconFile(path,L".exe")&&!FixedIconFile(path,L".dll"))return {};
    HICON largeIcon{},smallIcon{};
    ExtractIconExW(path.c_str(),index,&largeIcon,&smallIcon,1);
    LauncherIcon unused(smallIcon&&largeIcon&&smallIcon!=largeIcon?smallIcon:nullptr,ledger);
    return LauncherIcon(largeIcon?largeIcon:smallIcon,ledger);
}
inline LauncherIcon LinkIcon(const std::wstring& path,const LauncherLedger& ledger={}){
    if(!FixedIconFile(path,L".lnk"))return {};
    winrt::com_ptr<IShellLinkW> link;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(link.put()))))return {};
    auto persist=link.try_as<IPersistFile>();
    if(!persist||FAILED(persist->Load(path.c_str(),STGM_READ)))return {};
    // Read existing properties only; never Resolve, activate, or save the link.
    std::wstring location(32768,L'\0');int index{};
    if(SUCCEEDED(link->GetIconLocation(location.data(),int(location.size()),&index))){
        location.resize(wcsnlen_s(location.c_str(),location.size()));
        if(auto image=ResourceIcon(location,index,ledger);image.value)return image;
    }
    std::wstring target(32768,L'\0');
    if(FAILED(link->GetPath(target.data(),int(target.size()),nullptr,SLGP_RAWPATH)))return {};
    target.resize(wcsnlen_s(target.c_str(),target.size()));
    return ResourceIcon(target,0,ledger);
}
inline LauncherIcon CachedAppsFolderIcon(std::wstring_view target,const LauncherLedger& ledger={}){
    auto path=LauncherAppsFolderTarget(target);if(path.empty())return {};
    winrt::com_ptr<IShellItemImageFactory> factory;
    if(FAILED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(factory.put()))))return {};
    HBITMAP raw{};
    const auto flags=SIIGBF(SIIGBF_ICONONLY|SIIGBF_INCACHEONLY|SIIGBF_BIGGERSIZEOK);
    const auto hr=factory->GetImage(SIZE{32,32},flags,&raw);
    LauncherBitmap image(raw,ledger);
    if(FAILED(hr)||!raw)return {};
    BITMAP bm{};
    if(!GetObjectW(raw,sizeof(bm),&bm)||bm.bmWidth<=0||bm.bmHeight<=0||bm.bmWidth>256||bm.bmHeight>256)return {};
    ArtworkPixels pixels;pixels.w=UINT(bm.bmWidth);pixels.h=UINT(bm.bmHeight);pixels.bgra.resize(size_t(pixels.w)*pixels.h*4);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=bm.bmWidth;
    info.bmiHeader.biHeight=-bm.bmHeight;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    LauncherDC dc(CreateCompatibleDC(nullptr),ledger);if(!dc.value)return {};
    auto copied=GetDIBits(dc.value,raw,0,pixels.h,pixels.bgra.data(),&info,DIB_RGB_COLORS);
    if(copied!=int(pixels.h))return {};
    bool alphaPresent=false;
    for(size_t i=3;i<pixels.bgra.size();i+=4)if(pixels.bgra[i]){alphaPresent=true;break;}
    // Shell cache may return premultiplied BGRA. Convert back to straight
    // alpha before the shared icon conversion; opaque BGR gets full alpha.
    for(size_t i=0;i<pixels.bgra.size();i+=4){
        auto& alpha=pixels.bgra[i+3];
        if(!alphaPresent)alpha=255;
        else if(alpha)for(size_t j=0;j<3;++j)pixels.bgra[i+j]=BYTE((std::min)(255u,(unsigned(pixels.bgra[i+j])*255u+alpha/2)/alpha));
    }
    return IconFromPixels(pixels,ledger);
}
inline LauncherIcon ReadLauncherIcon(const CenterLauncher& entry,const LauncherLedger& ledger){
    if(auto image=ImageFileIcon(entry.iconPath,ledger);image.value)return image;
    if(auto image=ResourceIcon(entry.iconPath,0,ledger);image.value)return image;
    if(auto image=LinkIcon(entry.iconPath,ledger);image.value)return image;
    if(entry.action.kind!=input::CustomKind::Launch)return {};
    if(auto image=ResourceIcon(entry.action.target,0,ledger);image.value)return image;
    if(auto image=LinkIcon(entry.action.target,ledger);image.value)return image;
    return CachedAppsFolderIcon(entry.action.target,ledger);
}
struct LauncherIconRequest:CenterRequest {
    size_t page{};
    uint64_t revision{};
    std::array<LauncherIcon,LauncherPageSize> icons;
    LauncherIconRequest(uint64_t gen,uint64_t rev,size_t p):CenterRequest(gen),page(p),revision(rev){}
};
inline bool LauncherIconsCurrent(const LauncherIconRequest& req,uint64_t gen,uint64_t rev,size_t page,bool visible)noexcept{
    return CenterResultCurrent(req,gen,visible)&&req.revision==rev&&req.page==page;
}
inline void FetchLauncherIcons(WaitableJobThread& worker,std::shared_ptr<LauncherIconRequest> request,std::vector<CenterLauncher> entries,LauncherLedger ledger)noexcept{
    if(!worker.Start([request,entries=std::move(entries),ledger=std::move(ledger)]() noexcept{
            bool ok=false;const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
            try{
                for(size_t i=0;SUCCEEDED(com)&&i<entries.size()&&i<LauncherPageSize&&request->Live();++i)
                    request->icons[i]=ReadLauncherIcon(entries[i],ledger);
                ok=SUCCEEDED(com)&&request->Live();
            }catch(...){}
            if(SUCCEEDED(com))CoUninitialize();request->Finish(ok);
        }))request->Finish(false);
}
}