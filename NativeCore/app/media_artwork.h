#pragma once
#include "center_controls.h"
#include <winrt/Windows.Storage.Streams.h>
#include <wincodec.h>
#include <vector>
#include <algorithm>
namespace touchtoys::app {
constexpr uint64_t MaxArtworkBytes=8ull*1024*1024;
constexpr UINT MaxArtworkDimension=4096,ArtworkOutput=256;
inline bool ArtworkSizeAllowed(uint64_t bytes,UINT w,UINT h)noexcept{
    return bytes>0&&bytes<=MaxArtworkBytes&&w&&h&&w<=MaxArtworkDimension&&h<=MaxArtworkDimension&&uint64_t(w)*h<=16ull*1024*1024;
}
struct ArtworkPixels {
    UINT w{},h{};
    std::vector<BYTE> bgra;
    bool Valid()const noexcept{return w&&h&&w<=ArtworkOutput&&h<=ArtworkOutput&&bgra.size()==size_t(w)*h*4;}
};
inline std::pair<UINT,UINT> ArtworkScaledSize(UINT w,UINT h)noexcept{
    if(!w||!h)return {};
    if(w<=ArtworkOutput&&h<=ArtworkOutput)return {w,h};
    if(w>=h)return {ArtworkOutput,(std::max)(1u,UINT(uint64_t(h)*ArtworkOutput/w))};
    return {(std::max)(1u,UINT(uint64_t(w)*ArtworkOutput/h)),ArtworkOutput};
}
inline ArtworkPixels DecodeArtwork(const std::vector<BYTE>& bytes,bool opaque=true){
    ArtworkPixels out;
    if(bytes.empty()||bytes.size()>MaxArtworkBytes)return out;
    winrt::com_ptr<IWICImagingFactory> factory;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.put()))))return out;
    winrt::com_ptr<IWICStream> stream;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if(FAILED(factory->CreateStream(stream.put()))||FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),DWORD(bytes.size())))||
       FAILED(factory->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnDemand,decoder.put()))||
       FAILED(decoder->GetFrame(0,frame.put())))return out;
    UINT w{},h{};
    if(FAILED(frame->GetSize(&w,&h))||!ArtworkSizeAllowed(bytes.size(),w,h))return out;
    auto [sw,sh]=ArtworkScaledSize(w,h);
    winrt::com_ptr<IWICBitmapScaler> scaler;
    IWICBitmapSource* source=frame.get();
    if(sw!=w||sh!=h){
        if(FAILED(factory->CreateBitmapScaler(scaler.put()))||FAILED(scaler->Initialize(source,sw,sh,WICBitmapInterpolationModeFant)))return out;
        source=scaler.get();
    }
    winrt::com_ptr<IWICFormatConverter> converter;
    if(FAILED(factory->CreateFormatConverter(converter.put()))||FAILED(converter->Initialize(source,GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return out;
    out.bgra.resize(size_t(sw)*sh*4);
    if(FAILED(converter->CopyPixels(nullptr,sw*4,UINT(out.bgra.size()),out.bgra.data())))return {};
    // Composite transparency against a neutral dark background for GDI.
    if(opaque)for(size_t i=0;i<out.bgra.size();i+=4){
        auto alpha=out.bgra[i+3];
        for(unsigned c=0;c<3;++c)out.bgra[i+c]=BYTE((unsigned(out.bgra[i+c])*alpha+24u*(255-alpha))/255u);
        out.bgra[i+3]=255;
    }
    out.w=sw;out.h=sh;return out;
}
struct ArtworkRequest:CenterRequest{
    uint64_t revision{};
    ArtworkPixels pixels;
    ArtworkRequest(uint64_t gen,uint64_t rev):CenterRequest(gen),revision(rev){}
};
inline bool ArtworkCurrent(const ArtworkRequest& request,uint64_t generation,uint64_t revision,bool visible)noexcept{
    return CenterResultCurrent(request,generation,visible)&&request.revision==revision;
}
inline winrt::fire_and_forget FetchArtwork(CenterCoroutineFrame<ArtworkRequest,CenterMediaSession> work){
    auto& request=work.request;auto& session=std::get<0>(work.args);
    bool ok=false;
    try{
        if(request->Live()&&session){
            auto properties=co_await session.TryGetMediaPropertiesAsync();
            if(properties&&request->Live()){
                auto thumbnail=properties.Thumbnail();
                if(thumbnail&&request->Live()){
                    auto stream=co_await thumbnail.OpenReadAsync();
                    if(stream&&request->Live()&&stream.Size()>0&&stream.Size()<=MaxArtworkBytes){
                        auto size=UINT(stream.Size());
                        winrt::Windows::Storage::Streams::Buffer buffer(size);
                        if(!request->Live()){work.Finish(false);co_return;}
                        auto data=co_await stream.ReadAsync(buffer,size,winrt::Windows::Storage::Streams::InputStreamOptions::None);
                        if(request->Live()&&data&&data.Length()==size){
                            auto reader=winrt::Windows::Storage::Streams::DataReader::FromBuffer(data);
                            std::vector<BYTE> bytes(size);reader.ReadBytes(bytes);
                            co_await winrt::resume_background();
                            if(request->Live()){request->pixels=DecodeArtwork(bytes);ok=request->pixels.Valid();}
                        }
                    }
                }
            }
        }
    }catch(...){}
    work.Finish(ok);
}
}