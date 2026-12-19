#pragma once
#include <windows.h>
#include <wincodec.h>
#include <winrt/base.h>
#include <vector>
#include <string>
#include <algorithm>
#include <array>
#include <map>
#include <memory>
namespace touchtoys::ui {
struct RasterIcon {
    UINT width{},height{};
    using Pixels=std::vector<BYTE>;
    std::shared_ptr<const Pixels> pixels;
    const BYTE* Data()const noexcept{return pixels?pixels->data():nullptr;}
    bool Valid() const noexcept {return width && height && pixels && !pixels->empty();}
private:
    // Cache only metadata + weak ownership. Last visible consumer frees pixels.
    using FileKey=std::array<DWORD,9>;
    struct Entry {UINT width,height;std::weak_ptr<const Pixels> pixels;};
    inline static thread_local std::map<FileKey,Entry> cache_;
public:
    static void Prune()noexcept{
        std::erase_if(cache_,[](const auto& e){return e.second.pixels.expired();});
    }
    static RasterIcon Load(const std::wstring& path) {
        if(path.find(L'\0')!=std::wstring::npos) return {};
        // User-owned local icon files only; no UNC/device paths or remote decoders.
        if(path.size()<4 || path[1]!=L':' || (path[2]!=L'\\' && path[2]!=L'/')) return {};
        wchar_t root[]={path[0],L':',L'\\',0};
        if(GetDriveTypeW(root)!=DRIVE_FIXED) return {};
        // Read and identify the same handle; deny concurrent writes/deletion and
        // reject a final-component reparse point, as before.
        HANDLE raw=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(raw==INVALID_HANDLE_VALUE)return {};
        winrt::handle file{raw};BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(raw,&info)||
            (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||
            GetFileType(raw)!=FILE_TYPE_DISK||info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>8*1024*1024)return {};
        const FileKey key{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow,
            info.ftCreationTime.dwHighDateTime,info.ftCreationTime.dwLowDateTime,
            info.ftLastWriteTime.dwHighDateTime,info.ftLastWriteTime.dwLowDateTime,
            info.nFileSizeHigh,info.nFileSizeLow};
        const bool cacheable=info.nFileIndexHigh||info.nFileIndexLow;
        Prune();
        if(cacheable)if(auto it=cache_.find(key);it!=cache_.end())
            if(auto p=it->second.pixels.lock())return {it->second.width,it->second.height,std::move(p)};
        std::vector<BYTE> bytes(info.nFileSizeLow);
        DWORD count{};
        if(!ReadFile(raw,bytes.data(),DWORD(bytes.size()),&count,nullptr)||count!=bytes.size())return {};
        winrt::com_ptr<IWICImagingFactory> factory;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.put())))) return {};
        winrt::com_ptr<IWICStream> stream;
        if(FAILED(factory->CreateStream(stream.put()))||
            FAILED(stream->InitializeFromMemory(bytes.data(),DWORD(bytes.size()))))return {};
        winrt::com_ptr<IWICBitmapDecoder> decoder;
        if(FAILED(factory->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnDemand,decoder.put())))return {};
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        if(FAILED(decoder->GetFrame(0,frame.put()))) return {};
        RasterIcon icon;
        if(FAILED(frame->GetSize(&icon.width,&icon.height)) || !icon.width || !icon.height || icon.width>512 || icon.height>512) return {};
        winrt::com_ptr<IWICFormatConverter> converter;
        if(FAILED(factory->CreateFormatConverter(converter.put())) ||
            FAILED(converter->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return {};
        auto decoded=std::make_shared<Pixels>(size_t(icon.width)*icon.height*4);
        if(FAILED(converter->CopyPixels(nullptr,icon.width*4,UINT(decoded->size()),decoded->data())))return {};
        icon.pixels=std::move(decoded);
        // Bounded weak metadata even with many simultaneously visible icons.
        if(cacheable&&cache_.size()<256)cache_.insert_or_assign(key,Entry{icon.width,icon.height,icon.pixels});
        return icon;
    }
    void DrawGdi(HDC target,int x,int y,int extent) const {
        if(!Valid() || extent<=0) return;
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=LONG(width);info.bmiHeader.biHeight=-LONG(height);
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void* bits{};auto bitmap=CreateDIBSection(target,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!bitmap || !bits) {if(bitmap) DeleteObject(bitmap);return;}
        memcpy(bits,Data(),pixels->size());
        auto dc=CreateCompatibleDC(target);
        if(dc) {
            auto old=SelectObject(dc,bitmap);
            const double scale=double(extent)/std::max(width,height);
            const int w=std::max(1,int(width*scale)),h=std::max(1,int(height*scale));
            AlphaBlend(target,x-w/2,y-h/2,w,h,dc,0,0,int(width),int(height),BLENDFUNCTION{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
            SelectObject(dc,old);DeleteDC(dc);
        }
        DeleteObject(bitmap);
    }
};
}
