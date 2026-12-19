#pragma once
#include <cstddef>

namespace touchtoys::ui {
// No HWND ownership here. The component supplies the actual hide/show and
// resource confirmation operations. Never stop after the first failed node.
template<class Exists,class Hide,class Hidden>
bool HidePresentationSet(size_t count,Exists exists,Hide hide,Hidden hidden){
    bool any=false;
    for(size_t i=0;i<count;++i)if(exists(i)){any=true;hide(i);}
    bool confirmed=any;
    for(size_t i=0;i<count;++i)if(exists(i)&&!hidden(i))confirmed=false;
    return confirmed;
}
template<class Exists,class Show,class Visible,class Hide,class Hidden>
bool RestorePresentationSet(size_t count,Exists exists,Show show,Visible visible,Hide hide,Hidden hidden){
    // Preflight every node before opening any one of them.
    bool any=false;
    for(size_t i=0;i<count;++i)if(exists(i)){any=true;if(!hidden(i))return false;}
    if(!any)return false;
    for(size_t i=0;i<count;++i)if(exists(i)&&(!show(i)||!visible(i))){
        HidePresentationSet(count,exists,hide,hidden);
        return false;
    }
    for(size_t i=0;i<count;++i)if(exists(i)&&!visible(i)){
        HidePresentationSet(count,exists,hide,hidden);
        return false;
    }
    return true;
}
}
