#pragma once
#include <windows.h>
#include <charconv>
#include <string_view>

namespace touchtoys::app {
// This is feature availability, never input authorization. Missing/invalid
// data cannot enable the feature. Pending means another change raced the read.
enum class CoreTabletSetting { Unavailable, Disabled, Enabled, Pending };
inline constexpr size_t CoreSettingsMaxBytes=8u*1024*1024;

namespace core_json {
// Validate the entire document, not just the interesting property. The
// settings writer emits standard UTF-8 JSON, with bounded nesting. No DOM,
// UTF-16 copy, COM apartment, WinRT activation, or allocation by the parser.
class TabletReader {
    std::string_view bytes_;
    size_t pos_{};
    const std::string_view key_;
    static constexpr unsigned maxDepth_=128;
    bool found_{};
    CoreTabletSetting setting_;
    char Peek()const noexcept{return pos_<bytes_.size()?bytes_[pos_]:'\0';}
    bool Take(char c)noexcept{if(pos_>=bytes_.size()||bytes_[pos_]!=c)return false;++pos_;return true;}
    void Space()noexcept{while(pos_<bytes_.size()&&(Peek()==' '||Peek()=='\t'||Peek()=='\r'||Peek()=='\n'))++pos_;}
    bool Literal(std::string_view value)noexcept{
        if(bytes_.substr(pos_,value.size())!=value)return false;
        pos_+=value.size();return true;
    }
    static int Hex(char c)noexcept{
        if(c>='0'&&c<='9')return c-'0';
        if(c>='a'&&c<='f')return c-'a'+10;
        if(c>='A'&&c<='F')return c-'A'+10;
        return -1;
    }
    bool Hex4(unsigned& code)noexcept{
        code=0;
        for(unsigned i=0;i<4;++i){if(pos_==bytes_.size())return false;int digit=Hex(bytes_[pos_++]);if(digit<0)return false;code=(code<<4)|unsigned(digit);}
        return true;
    }
    bool String(bool* match=nullptr)noexcept{
        if(!Take('"'))return false;
        bool equal=match!=nullptr;size_t index=0;
        while(pos_<bytes_.size()){
            unsigned code=static_cast<unsigned char>(bytes_[pos_++]);
            if(code=='"'){if(match)*match=equal&&index==key_.size();return true;}
            if(code<0x20)return false;
            if(code=='\\'){
                if(pos_==bytes_.size())return false;
                switch(bytes_[pos_++]){
                case '"':code='"';break;case '\\':code='\\';break;case '/':code='/';break;
                case 'b':code=8;break;case 'f':code=12;break;case 'n':code=10;break;
                case 'r':code=13;break;case 't':code=9;break;
                case 'u':
                    if(!Hex4(code))return false;
                    if(code>=0xd800&&code<=0xdbff){
                        unsigned low{};if(!Take('\\')||!Take('u')||!Hex4(low)||low<0xdc00||low>0xdfff)return false;
                        code=0x10000+((code-0xd800)<<10)+(low-0xdc00);
                    }else if(code>=0xdc00&&code<=0xdfff)return false;
                    break;
                default:return false;
                }
            }
            // UTF-8 was validated for the entire input. Non-ASCII bytes
            // cannot match this ASCII key; no decoding/copying is needed.
            if(equal){if(index>=key_.size()||code!=static_cast<unsigned char>(key_[index]))equal=false;else ++index;}
        }
        return false;
    }
    static bool Digit(char c)noexcept{return c>='0'&&c<='9';}
    bool Number()noexcept{
        const size_t start=pos_;
        Take('-');
        if(!Take('0')){if(Peek()<'1'||Peek()>'9')return false;while(Digit(Peek()))++pos_;}
        if(Take('.')){if(!Digit(Peek()))return false;while(Digit(Peek()))++pos_;}
        if(Peek()=='e'||Peek()=='E'){
            ++pos_;if(Peek()=='+'||Peek()=='-')++pos_;
            if(!Digit(Peek()))return false;while(Digit(Peek()))++pos_;
        }
        // Windows.Data.Json stores numbers as doubles. Reject non-finite
        // or out-of-range representations rather than admitting malformed
        // settings on a path that previously could not parse them.
        double value{};const auto* end=bytes_.data()+pos_;
        const auto parsed=std::from_chars(bytes_.data()+start,end,value,std::chars_format::general);
        return parsed.ec==std::errc{}&&parsed.ptr==end;
    }
    bool Value(unsigned depth)noexcept{
        Space();if(depth>maxDepth_)return false;
        switch(Peek()){
        case '{':return Object(depth,false);
        case '[':
            ++pos_;Space();if(Take(']'))return true;
            for(;;){if(!Value(depth+1))return false;Space();if(Take(']'))return true;if(!Take(','))return false;}
        case '"':return String();
        case 't':return Literal("true");
        case 'f':return Literal("false");
        case 'n':return Literal("null");
        default:return Number();
        }
    }
    bool Object(unsigned depth,bool root)noexcept{
        if(!Take('{'))return false;Space();if(Take('}'))return true;
        for(;;){
            Space();bool match=false;if(!String(root?&match:nullptr))return false;Space();if(!Take(':'))return false;Space();
            if(match){
                // Canonical writer produces one property. Ambiguous duplicate
                // admission must fail closed even if a DOM would select one.
                if(found_)return false;found_=true;
                if(Literal("true"))setting_=CoreTabletSetting::Enabled;
                else if(Literal("false"))setting_=CoreTabletSetting::Disabled;
                else return false;
            }else if(!Value(depth+1))return false;
            Space();if(Take('}'))return true;if(!Take(','))return false;
        }
    }
public:
    TabletReader(std::string_view bytes,std::string_view key,CoreTabletSetting missing)noexcept
        :bytes_(bytes),key_(key),setting_(missing){}
    CoreTabletSetting Read()noexcept{
        Space();if(!Object(0,true))return CoreTabletSetting::Unavailable;
        Space();return pos_==bytes_.size()?setting_:CoreTabletSetting::Unavailable;
    }
};
}
inline CoreTabletSetting ParseCoreBooleanSetting(std::string_view bytes,std::string_view key,CoreTabletSetting missing)noexcept{
    if(bytes.empty()||bytes.size()>CoreSettingsMaxBytes)return CoreTabletSetting::Unavailable;
    if(bytes.starts_with("\xEF\xBB\xBF"))bytes.remove_prefix(3);
    if(bytes.empty()||!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0))return CoreTabletSetting::Unavailable;
    return core_json::TabletReader(bytes,key,missing).Read();
}
inline CoreTabletSetting ParseCoreTabletSetting(std::string_view bytes)noexcept{
    return ParseCoreBooleanSetting(bytes,"RunOnlyInTabletMode",CoreTabletSetting::Disabled);
}
inline CoreTabletSetting ParseModeSwitchNotifications(std::string_view bytes)noexcept{
    return ParseCoreBooleanSetting(bytes,"ShowModeSwitchNotifications",CoreTabletSetting::Enabled);
}
}
