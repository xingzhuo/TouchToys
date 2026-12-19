#pragma once
#include "../app/modal_cancellation.h"
#include "../app/native_settings.h"
#include "../app/packaged_activation.h"
#include "supervisor_signer_config.h"
#include "../app/text.h"
#include "../input/desktop_gate.h"
#include <commctrl.h>
#include "launcher_editor.h"
namespace touchtoys::ui {
enum class NativeSettingsResult { Cancel,Save,Advanced,Export,Import,Reset,ResetKeepLaunchers };
struct NativeSettingsDialog {
    app::NativeSettingsFields before;
    bool allowAdvanced=true;
    app::NativeSettingsEdit edit;
    HWND language{},scale{},material{},error{},radius{},tint{};
    std::array<HWND,app::NativeGlassSpecs.size()> glass{};
    HWND navigation{},stageMaterial{},globalMaterial{};
    std::array<HWND,app::OverlayMaterialGroups.size()> overlayMaterials{};
    std::array<HWND,app::NativeOverlaySpecs.size()> overlays{};
        std::array<std::vector<HWND>,19> pages;
    HWND shapePick{},shapeName{},shapeFingers{},shapeCanvas{},shapeAction{},shapeKeys{},shapeApply{},shapeRemove{},shapeStatus{};
    std::vector<std::optional<app::CustomGestureEdit>> shapePending;
    input::Stroke shapeDraft,shapeBackup;
    bool shapeDrawing{},shapeChanged{},shapeBackupChanged{};
    int ShapeSelection()const noexcept{
        auto i=SendMessageW(shapePick,CB_GETCURSEL,0,0);
        return i>=0&&size_t(i)<before.customGestures.size()?int(i):-1;
    }
    bool ShapeScopeAvailable(const app::CustomGestureScope& s)const noexcept{
        for(const auto& p:profileEdits)if(p.remove&&!s.target.empty()&&p.index==s.profile&&p.target==s.target)return false;
        return true;
    }
    bool ShapeEditable()const noexcept{
        int i=ShapeSelection();return i>=0&&before.customGestures[i].editable&&ShapeScopeAvailable(before.customGestures[i].scope)&&!(shapePending[i]&&shapePending[i]->remove);
    }
    void CancelShapeCapture(){
        if(!shapeDrawing)return;
        shapeDrawing=false;shapeDraft=std::move(shapeBackup);shapeChanged=shapeBackupChanged;
        if(GetCapture()==shapeCanvas)ReleaseCapture();InvalidateRect(shapeCanvas,nullptr,FALSE);
    }
    void ShapePointAt(LPARAM lp){
        RECT r{};GetClientRect(shapeCanvas,&r);
        input::ShapePoint p{double(std::clamp(int(short(LOWORD(lp))),0,(std::max)(0,int(r.right)-1))),
            double(std::clamp(int(short(HIWORD(lp))),0,(std::max)(0,int(r.bottom)-1)))};
        if(shapeDraft.empty()||input::Distance(shapeDraft.back(),p)>=2){
            if(shapeDraft.size()>=512)shapeDraft.back()=p;else shapeDraft.push_back(p);
        }
        InvalidateRect(shapeCanvas,nullptr,FALSE);
    }
    static LRESULT CALLBACK ShapeCanvasProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref){
        auto* d=reinterpret_cast<NativeSettingsDialog*>(ref);
        switch(msg){
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);
            FillRect(dc,&r,GetSysColorBrush(COLOR_WINDOW));
            if(!d->shapeDraft.empty()){
                auto& points=d->shapeDraft;
                double minX=points.front().x,maxX=minX,minY=points.front().y,maxY=minY;
                for(auto p:points){minX=(std::min)(minX,p.x);maxX=(std::max)(maxX,p.x);minY=(std::min)(minY,p.y);maxY=(std::max)(maxY,p.y);}
                const double scale=d->shapeDrawing?1.0:(std::min)((std::max)(1.,r.right-16.)/(std::max)(1.,maxX-minX),(std::max)(1.,r.bottom-16.)/(std::max)(1.,maxY-minY));
                auto map=[&](input::ShapePoint p){
                    return POINT{LONG(std::lround(d->shapeDrawing?p.x:(p.x-(minX+maxX)*.5)*scale+r.right*.5)),LONG(std::lround(d->shapeDrawing?p.y:(p.y-(minY+maxY)*.5)*scale+r.bottom*.5))};
                };
                auto pen=CreatePen(PS_SOLID,2,GetSysColor(COLOR_WINDOWTEXT));auto old=SelectObject(dc,pen);
                auto p=map(points.front());MoveToEx(dc,p.x,p.y,nullptr);
                for(auto pt:points){p=map(pt);LineTo(dc,p.x,p.y);}
                auto start=map(points.front());Ellipse(dc,start.x-3,start.y-3,start.x+3,start.y+3);
                SelectObject(dc,old);DeleteObject(pen);
            }else{
                SetBkMode(dc,TRANSPARENT);SetTextColor(dc,GetSysColor(COLOR_GRAYTEXT));
                DrawTextW(dc,L"Draw a continuous stroke here",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
            }
            EndPaint(hwnd,&ps);return 0;
        }
        case WM_ERASEBKGND:return 1;
        case WM_LBUTTONDOWN:
            if(d->ShapeEditable()&&input::DesktopGate{}.CanInteract()){
                d->CancelShapeCapture();d->shapeBackup=d->shapeDraft;d->shapeBackupChanged=d->shapeChanged;
                d->shapeDraft.clear();d->shapeDrawing=true;SetCapture(hwnd);
                if(GetCapture()!=hwnd){d->CancelShapeCapture();return 0;}
                d->ShapePointAt(lp);
            }return 0;
        case WM_MOUSEMOVE:
            if(d->shapeDrawing){if(!input::DesktopGate{}.CanInteract()||!(wp&MK_LBUTTON))d->CancelShapeCapture();else d->ShapePointAt(lp);}return 0;
        case WM_LBUTTONUP:
            if(d->shapeDrawing){
                if(!input::DesktopGate{}.CanInteract()){d->CancelShapeCapture();return 0;}
                d->ShapePointAt(lp);
                if(input::Length(d->shapeDraft)<12||!app::CustomStrokeValid(d->shapeDraft)){d->CancelShapeCapture();SetWindowTextW(d->shapeStatus,L"Stroke too short.");return 0;}
                d->shapeDrawing=false;d->shapeChanged=true;d->shapeBackup.clear();if(GetCapture()==hwnd)ReleaseCapture();
                InvalidateRect(hwnd,nullptr,FALSE);
            }return 0;
        case WM_CAPTURECHANGED:case WM_CANCELMODE:d->CancelShapeCapture();return 0;
        case WM_NCDESTROY:RemoveWindowSubclass(hwnd,ShapeCanvasProc,id);break;
        }
        return DefSubclassProc(hwnd,msg,wp,lp);
    }
    void RefreshShape(){
        CancelShapeCapture();shapeDraft.clear();shapeChanged=false;
        auto i=ShapeSelection();SendMessageW(shapeAction,CB_RESETCONTENT,0,0);
        EnableWindow(shapeName,FALSE);EnableWindow(shapeFingers,FALSE);EnableWindow(shapeCanvas,FALSE);EnableWindow(shapeAction,FALSE);EnableWindow(shapeKeys,FALSE);EnableWindow(shapeApply,FALSE);EnableWindow(shapeRemove,FALSE);
        SetWindowTextW(shapeName,L"");SetWindowTextW(shapeFingers,L"");SetWindowTextW(shapeKeys,L"");
        SetWindowTextW(shapeStatus,L"Existing per-finger paths and unsupported actions are preserved.");
        if(i<0){InvalidateRect(shapeCanvas,nullptr,FALSE);return;}
        const auto& f=before.customGestures[i];const auto& pending=shapePending[i];
        auto name=pending&&pending->name?*pending->name:f.name;
        SetWindowTextW(shapeName,name.c_str());SetWindowTextW(shapeFingers,std::to_wstring(pending&&pending->fingers?*pending->fingers:f.fingers).c_str());
        shapeDraft=pending&&pending->points?*pending->points:f.points;InvalidateRect(shapeCanvas,nullptr,FALSE);
        if(!ShapeScopeAvailable(f.scope)||!f.editable)return;
        EnableWindow(shapeRemove,!f.add||pending.has_value());
        SetWindowTextW(shapeRemove,pending&&pending->remove?app::Tr(L"\u64a4\u9500\u5220\u9664"):app::Tr(L"\u5220\u9664"));
        if(pending&&pending->remove){SetWindowTextW(shapeStatus,L"Removal staged.");return;}
        const auto v=pending&&pending->action?*pending->action:f.action.value_or(app::BindingValue{});
        auto add=[&](const wchar_t* label,LPARAM data){
            auto n=SendMessageW(shapeAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));if(n>=0)SendMessageW(shapeAction,CB_SETITEMDATA,n,data);
        };
        add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
        for(size_t j=0;j<app::BindingCommands.size();++j)if(app::BindingValueValid(app::EdgeBindingCount,{app::BindingMode::Builtin,int(j),{}}))add(app::BindingCommands[j].data(),LPARAM(j+2));
        auto choice=v.mode==app::BindingMode::Disabled?0:v.mode==app::BindingMode::Keyboard?1:v.command+2;
        for(LRESULT n=0;n<SendMessageW(shapeAction,CB_GETCOUNT,0,0);++n)if(SendMessageW(shapeAction,CB_GETITEMDATA,n,0)==choice){SendMessageW(shapeAction,CB_SETCURSEL,n,0);break;}
        if(choice==1)SetWindowTextW(shapeKeys,app::FormatLauncherChord(v.keys).c_str());
        EnableWindow(shapeName,TRUE);EnableWindow(shapeFingers,TRUE);EnableWindow(shapeCanvas,TRUE);EnableWindow(shapeAction,TRUE);EnableWindow(shapeKeys,choice==1);EnableWindow(shapeApply,TRUE);
        SetWindowTextW(shapeStatus,L"Draw center path; enter 1-5 fingers. Apply, then Save.");
    }
    void StageShape(){
        if(shapeDrawing||!input::DesktopGate{}.CanInteract()||!ShapeEditable())return;
        int i=ShapeSelection();const auto& f=before.customGestures[i];
        auto p=shapePending[i].value_or(app::CustomGestureEdit{f.scope,f.index,f.add});
        auto name=ProfileText(shapeName,128);auto fingers=ReadInt(shapeFingers,1,5);
        auto selected=SendMessageW(shapeAction,CB_GETCURSEL,0,0);
        auto data=selected>=0?SendMessageW(shapeAction,CB_GETITEMDATA,selected,0):-99;
        app::BindingValue action;
        if(data==1){
            auto keys=app::ParseLauncherChord(ProfileText(shapeKeys,512));
            if(!keys){SetWindowTextW(shapeStatus,L"Invalid keyboard chord.");return;}
            action.mode=app::BindingMode::Keyboard;action.keys=std::move(*keys);
        }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){action.mode=app::BindingMode::Builtin;action.command=int(data-2);}
        else if(data!=0)return;
        if(!fingers||name.empty()||!app::CustomStrokeValid(shapeDraft)){SetWindowTextW(shapeStatus,L"Enter a name, 1-5 fingers and a valid stroke.");return;}
        if(f.add||name!=f.name)p.name=std::move(name);else p.name.reset();
        if(f.add||*fingers!=f.fingers)p.fingers=*fingers;else p.fingers.reset();
        if(f.add||shapeChanged)p.points=shapeDraft;
        if(f.add||action!=*f.action)p.action=std::move(action);else p.action.reset();
        if(!app::CustomGestureEditValid(p)){SetWindowTextW(shapeStatus,L"Invalid gesture.");return;}
        if(p.Empty())shapePending[i].reset();else shapePending[i]=std::move(p);
        RefreshShape();SetWindowTextW(shapeStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    void RemoveShape(HWND owner){
        int i=ShapeSelection();if(i<0||!input::DesktopGate{}.CanInteract()||!before.customGestures[i].editable||!ShapeScopeAvailable(before.customGestures[i].scope))return;
        const auto& f=before.customGestures[i];
        if(f.add||(shapePending[i]&&shapePending[i]->remove)){shapePending[i].reset();RefreshShape();return;}
        if(app::LifecycleMessageBox(owner,L"Remove this custom gesture?",L"TouchToys",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES||!input::DesktopGate{}.CanInteract())return;
        app::CustomGestureEdit e{f.scope,f.index};e.remove=true;shapePending[i]=std::move(e);RefreshShape();
    }
    HWND physicalPick{},physicalField{},physicalAction{},physicalText{},physicalApply{},physicalStatus{};
    std::vector<app::PhysicalBindingEdit> physicalPending;
    app::PhysicalListEdit physicalList;
    HWND physicalSource{},physicalAdd{},physicalRemove{},physicalUp{},physicalDown{},physicalReset{};
    void RefreshPhysicalList(int selected=0){
        SendMessageW(physicalPick,CB_RESETCONTENT,0,0);
        const wchar_t* sources[]={L"Keyboard / Other",L"Xbox",L"Pen"};
        auto add=[&](const std::wstring& label,LPARAM data){
            auto n=SendMessageW(physicalPick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            return n>=0&&SendMessageW(physicalPick,CB_SETITEMDATA,n,data)!=CB_ERR;
        };
        auto existing=[&](size_t i){
            const auto& f=before.physicalBindings[i];
            return add(std::wstring(sources[size_t(f.source)])+L" - "+std::to_wstring(f.index+1)+L" - "+physicalPending[i].name.value_or(f.name),LPARAM(i));
        };
        bool ok=true;
        if(before.physicalOrder){
            for(auto raw:physicalList.order){
                auto it=std::find_if(before.physicalBindings.begin(),before.physicalBindings.end(),[&](const auto& f){return f.index==raw;});
                if(it==before.physicalBindings.end()||!existing(size_t(it-before.physicalBindings.begin()))){ok=false;break;}
            }
            if(ok)for(size_t i=0;i<physicalList.additions.size();++i)
                if(!add(std::wstring(L"New - ")+sources[size_t(physicalList.additions[i])],-2-LPARAM(i))){ok=false;break;}
            if(ok)for(size_t i=0;i<before.physicalBindings.size();++i)
                if(!app::PhysicalLifecycleEligible(before.physicalBindings[i])&&!existing(i)){ok=false;break;}
        }else for(size_t i=0;i<before.physicalBindings.size();++i)if(!existing(i)){ok=false;break;}
        if(!ok)SendMessageW(physicalPick,CB_RESETCONTENT,0,0);
        else SendMessageW(physicalPick,CB_SETCURSEL,selected,0);
        RefreshPhysical();
    }
    void UpdatePhysicalList(){
        auto p=SendMessageW(physicalPick,CB_GETCURSEL,0,0);
        auto n=physicalList.order.size(),total=n+physicalList.additions.size();
        bool valid=before.physicalOrder.has_value();
        EnableWindow(physicalSource,valid&&total<512);EnableWindow(physicalAdd,valid&&total<512);
        EnableWindow(physicalRemove,valid&&p>=0&&size_t(p)<total);
        EnableWindow(physicalUp,valid&&p>0&&size_t(p)<n);
        EnableWindow(physicalDown,valid&&p>=0&&size_t(p)+1<n);
        EnableWindow(physicalReset,valid&&(physicalList.order!=*before.physicalOrder||!physicalList.additions.empty()));
    }
    void StagePhysicalList(HWND owner,int op){
        if(!before.physicalOrder||!input::DesktopGate{}.CanInteract())return;
        auto p=SendMessageW(physicalPick,CB_GETCURSEL,0,0);
        auto next=physicalList;auto n=next.order.size(),total=n+next.additions.size();
        if(op==0){
            auto source=SendMessageW(physicalSource,CB_GETCURSEL,0,0);if(source<0||source>2||total>=512)return;
            next.additions.push_back(app::PhysicalSource(source));p=LRESULT(total);
        }else if(op==4){next.order=*before.physicalOrder;next.additions.clear();p=0;}
        else{
            if(p<0||size_t(p)>=total)return;
            auto pos=size_t(p);
            if(op==1){
                if(app::LifecycleMessageBox(owner,L"Remove this input binding?",L"TouchToys",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES||!input::DesktopGate{}.CanInteract())return;
                if(pos<n)next.order.erase(next.order.begin()+pos);else next.additions.erase(next.additions.begin()+pos-n);
                if(pos+1==total)p=total>1?LRESULT(total-2):0;
            }else if(op==2){if(!pos||pos>=n)return;std::swap(next.order[pos],next.order[pos-1]);--p;}
            else if(op==3){if(pos+1>=n)return;std::swap(next.order[pos],next.order[pos+1]);++p;}
            else return;
        }
        if(!app::PhysicalListEditValid(next))return;
        physicalList=std::move(next);RefreshPhysicalList(int(p));
        SetWindowTextW(physicalStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u4fdd\u5b58\u540e\u91cd\u65b0\u6253\u5f00\u7f16\u8f91\u65b0\u589e\u9879\u3002"));
    }
    int PhysicalSelection()const noexcept{
        auto n=SendMessageW(physicalPick,CB_GETCURSEL,0,0);
        if(n<0)return -1;
        auto i=SendMessageW(physicalPick,CB_GETITEMDATA,n,0);
        return i>=0&&size_t(i)<before.physicalBindings.size()?int(i):-1;
    }
    int PhysicalField()const noexcept{
        auto n=SendMessageW(physicalField,CB_GETCURSEL,0,0);
        return n>=0?int(SendMessageW(physicalField,CB_GETITEMDATA,n,0)):-1;
    }
    void RefreshPhysicalField(){
        const auto i=PhysicalSelection(),field=PhysicalField();
        SendMessageW(physicalAction,CB_RESETCONTENT,0,0);SetWindowTextW(physicalText,L"");
        EnableWindow(physicalApply,FALSE);EnableWindow(physicalAction,FALSE);EnableWindow(physicalText,FALSE);
        SetWindowTextW(physicalStatus,app::Tr(L"\u4fdd\u7559\u5f53\u524d\u503c"));
        if(i<0||field<0)return;
        auto& f=before.physicalBindings[i];auto& e=physicalPending[i];
        if(!f.action)return;
        auto add=[&](const wchar_t* label,LPARAM data){
            auto n=SendMessageW(physicalAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
            if(n>=0)SendMessageW(physicalAction,CB_SETITEMDATA,n,data);
        };
        auto select=[&](LPARAM choice){
            for(LRESULT n=0;n<SendMessageW(physicalAction,CB_GETCOUNT,0,0);++n)
                if(SendMessageW(physicalAction,CB_GETITEMDATA,n,0)==choice){SendMessageW(physicalAction,CB_SETCURSEL,n,0);break;}
            EnableWindow(physicalAction,TRUE);
        };
        if(field==0){
            SetWindowTextW(physicalText,e.name.value_or(f.name).c_str());EnableWindow(physicalText,TRUE);
        }else if(field==1){
            const auto v=e.action.value_or(*f.action);
            add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
            for(size_t k=0;k<app::BindingCommands.size();++k)
                if(app::BindingValueValid(app::EdgeBindingCount,{app::BindingMode::Builtin,int(k),{}}))add(app::BindingCommands[k].data(),LPARAM(k+2));
            auto choice=v.mode==app::BindingMode::Disabled?0:v.mode==app::BindingMode::Keyboard?1:v.command+2;
            select(choice);EnableWindow(physicalText,choice==1);
            if(choice==1)SetWindowTextW(physicalText,app::FormatLauncherChord(v.keys).c_str());
        }else if(field==2){
            if(!f.chord)return;
            SetWindowTextW(physicalText,app::FormatLauncherChord(e.chord.value_or(*f.chord)).c_str());EnableWindow(physicalText,TRUE);
        }else if(field==3){
            if(!f.trigger)return;
            auto& names=f.source==app::PhysicalSource::Xbox?app::XboxTriggers:app::PenTriggers;
            for(size_t k=0;k<names.size();++k)add(names[k],LPARAM(k));
            select(e.trigger.value_or(*f.trigger));
        }else if(field==8){
            if(!f.mask)return;
            auto mask=unsigned(e.mask.value_or(*f.mask));
            for(auto b:app::XboxButtonChoices){
                auto label=std::wstring(mask&b.bit?L"[x] ":L"[ ] ")+b.name;add(label.c_str(),b.bit);
            }
            SendMessageW(physicalAction,CB_SETCURSEL,0,0);EnableWindow(physicalAction,TRUE);
            SetWindowTextW(physicalText,app::FormatXboxMask(mask).c_str());EnableWindow(physicalApply,TRUE);
            SetWindowTextW(physicalStatus,L"Select a button, then Apply to toggle it.");return;
        }else if(field==4||field==5){
            auto original=field==4?f.mask:f.hold;if(!original)return;
            SetWindowTextW(physicalText,std::to_wstring((field==4?e.mask:e.hold).value_or(*original)).c_str());EnableWindow(physicalText,TRUE);
        }else if(field==6||field==7){
            auto original=field==6?f.cancel:f.confirm;if(!original)return;
            if(field==7)add(L"Inherit",-1);
            add(L"Off",0);add(L"On",1);select((field==6?e.cancel:e.confirm).value_or(*original));
        }else return;
        EnableWindow(physicalApply,TRUE);
        SetWindowTextW(physicalStatus,app::Tr(L"\u4fee\u6539\u540e\u70b9\u51fb\u5e94\u7528\u914d\u7f6e\u3002"));
    }
    void RefreshPhysical(){
        SendMessageW(physicalField,CB_RESETCONTENT,0,0);
        auto i=PhysicalSelection();
        if(i>=0){
            auto add=[&](const wchar_t* label,int data){
                auto n=SendMessageW(physicalField,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
                if(n>=0)SendMessageW(physicalField,CB_SETITEMDATA,n,data);
            };
            const auto source=before.physicalBindings[i].source;
            add(L"Name",0);add(L"Action",1);
            if(source==app::PhysicalSource::Keyboard)add(L"Trigger chord",2);
            else {add(L"Trigger",3);if(source==app::PhysicalSource::Xbox){add(L"Xbox buttons",8);add(L"Button mask (decimal)",4);add(L"Hold (ms)",5);add(L"Cancel on release",6);}add(L"Wheel confirm with A",7);}
            SendMessageW(physicalField,CB_SETCURSEL,0,0);
        }
        RefreshPhysicalField();UpdatePhysicalList();
    }
    static std::optional<int> PhysicalNumber(std::wstring_view s,int min,int max){
        if(s.empty()||s.size()>6)return {};
        int n=0;for(auto c:s){if(c<L'0'||c>L'9')return {};n=n*10+int(c-L'0');}
        return n>=min&&n<=max?std::optional<int>(n):std::nullopt;
    }
    void StagePhysical(){
        if(!input::DesktopGate{}.CanInteract())return;
        int i=PhysicalSelection(),field=PhysicalField();
        if(i<0||field<0||!IsWindowEnabled(physicalApply))return;
        auto& f=before.physicalBindings[i];auto e=physicalPending[i];
        if(!f.action)return;
        auto selected=SendMessageW(physicalAction,CB_GETCURSEL,0,0);
        auto data=selected>=0?SendMessageW(physicalAction,CB_GETITEMDATA,selected,0):-99;
        auto invalid=[&]{SetWindowTextW(physicalStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));};
        if(field==0){
            auto value=ProfileText(physicalText,256);
            if(!app::LauncherPropertyText(value,256,false)){invalid();return;}
            if(value==f.name)e.name.reset();else e.name=std::move(value);
        }else if(field==1){
            app::BindingValue value;
            if(data==1){
                auto chord=app::ParseLauncherChord(ProfileText(physicalText,512));
                if(!chord){invalid();return;}
                value.mode=app::BindingMode::Keyboard;value.keys=std::move(*chord);
            }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){value.mode=app::BindingMode::Builtin;value.command=int(data-2);}
            else if(data!=0)return;
            if(value==*f.action)e.action.reset();else e.action=std::move(value);
        }else if(field==2){
            if(!f.chord)return;
            auto text=ProfileText(physicalText,512);
            if(text==app::FormatLauncherChord(*f.chord))e.chord.reset();
            else{
                auto chord=app::ParseLauncherChord(text);
                if(!chord||!app::PhysicalChordValid(*chord)){invalid();return;}
                e.chord=std::move(*chord);
            }
        }else if(field==8){
            if(!f.mask||selected<0)return;
            auto it=std::find_if(app::XboxButtonChoices.begin(),app::XboxButtonChoices.end(),[&](auto b){return LPARAM(b.bit)==data;});
            if(it==app::XboxButtonChoices.end())return;
            auto mask=e.mask.value_or(*f.mask)^int(it->bit);
            if(!app::PhysicalMaskValid(mask)){invalid();return;}
            if(mask==*f.mask)e.mask.reset();else e.mask=mask;
        }else if(field==4||field==5){
            auto& target=field==4?e.mask:e.hold;auto original=field==4?f.mask:f.hold;
            auto value=PhysicalNumber(ProfileText(physicalText,6),field==4?1:200,field==4?0x3f3ff:5000);
            if(!original||!value||(field==4&&!app::PhysicalMaskValid(*value))){invalid();return;}
            if(*value==*original)target.reset();else target=*value;
        }else if(field==3||field==6||field==7){
            if(selected<0)return;
            auto& target=field==3?e.trigger:field==6?e.cancel:e.confirm;
            auto original=field==3?f.trigger:field==6?f.cancel:f.confirm;
            if(!original)return;
            if(data==*original)target.reset();else target=int(data);
        }else return;
        if(!app::PhysicalBindingEditValid(e)){invalid();return;}
        physicalPending[i]=std::move(e);if(field==8){RefreshPhysicalField();return;}SetWindowTextW(physicalStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    HWND tabletSlot{},tabletAction{},tabletKeys{},tabletApply{},tabletStatus{};
    app::TabletBindingArray tabletPending{};
    void RefreshTabletBinding(){
        auto slot=SendMessageW(tabletSlot,CB_GETCURSEL,0,0);
        SendMessageW(tabletAction,CB_RESETCONTENT,0,0);SetWindowTextW(tabletKeys,L"");
        EnableWindow(tabletApply,FALSE);EnableWindow(tabletAction,FALSE);EnableWindow(tabletKeys,FALSE);
        SetWindowTextW(tabletStatus,app::Tr(L"\u65e7\u7248\u6216\u4e0d\u652f\u6301\u7684\u7ed1\u5b9a\uff0c\u4fdd\u7559\u539f\u503c\u3002"));
        if(slot<0||size_t(slot)>=app::TabletBindingCount||!before.tabletBindings[slot])return;
        const auto v=tabletPending[slot].value_or(*before.tabletBindings[slot]);
        auto add=[&](const wchar_t* label,LPARAM data){
            auto n=SendMessageW(tabletAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
            if(n>=0)SendMessageW(tabletAction,CB_SETITEMDATA,n,data);
        };
        add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
        for(size_t i=0;i<app::BindingCommands.size();++i)
            if(app::BindingValueValid(app::EdgeBindingCount,{app::BindingMode::Builtin,int(i),{}}))
                add(app::BindingCommands[i].data(),LPARAM(i+2));
        const LPARAM choice=v.mode==app::BindingMode::Disabled?0:v.mode==app::BindingMode::Keyboard?1:v.command+2;
        for(LRESULT n=0;n<SendMessageW(tabletAction,CB_GETCOUNT,0,0);++n)
            if(SendMessageW(tabletAction,CB_GETITEMDATA,n,0)==choice){SendMessageW(tabletAction,CB_SETCURSEL,n,0);break;}
        EnableWindow(tabletAction,TRUE);EnableWindow(tabletKeys,choice==1);EnableWindow(tabletApply,TRUE);
        if(choice==1)SetWindowTextW(tabletKeys,app::FormatLauncherChord(v.keys).c_str());
        SetWindowTextW(tabletStatus,app::Tr(L"\u9009\u62e9\u52a8\u4f5c\u540e\u70b9\u51fb\u5e94\u7528\u7ed1\u5b9a\u3002"));
    }
    void StageTabletBinding(){
        if(!input::DesktopGate{}.CanInteract())return;
        auto slot=SendMessageW(tabletSlot,CB_GETCURSEL,0,0),choice=SendMessageW(tabletAction,CB_GETCURSEL,0,0);
        if(slot<0||size_t(slot)>=app::TabletBindingCount||!before.tabletBindings[slot]||choice<0)return;
        auto data=SendMessageW(tabletAction,CB_GETITEMDATA,choice,0);
        app::BindingValue value;
        if(data==1){
            auto parsed=app::ParseLauncherChord(ProfileText(tabletKeys,512));
            if(!parsed){SetWindowTextW(tabletStatus,app::Tr(L"\u65e0\u6548\u7684\u7ec4\u5408\u952e\uff0c\u4f8b\u5982 Ctrl + Shift + S"));return;}
            value.mode=app::BindingMode::Keyboard;value.keys=std::move(*parsed);
        }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){value.mode=app::BindingMode::Builtin;value.command=int(data-2);}
        else if(data!=0)return;
        if(!app::BindingValueValid(app::EdgeBindingCount,value))return;
        if(value==*before.tabletBindings[slot])tabletPending[slot].reset();else tabletPending[slot]=std::move(value);
        SetWindowTextW(tabletStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    HWND bindingSlot{},bindingAction{},bindingKeys{},bindingApply{},bindingStatus{},bindingScope{},profileEnabled{};
    std::vector<app::GestureProfileEdit> profileEdits;
    std::vector<app::OverlayProfileEdit> overlayProfileEdits;
    std::vector<app::OverlayItemEdit> itemEdits;
    std::vector<app::OverlayItemListEdit> itemLists;
    HWND itemAdd{},itemRemove{},itemUp{},itemDown{},itemReset{},itemPreset{};
    void UpdateItemLifecycle(){
        auto g=ItemGroupIndex();auto pos=SendMessageW(itemPick,CB_GETCURSEL,0,0);
        bool active=g>=0&&before.overlayItems[g].listEditable;
        bool canAdd=false,canRemove=false,canUp=false,canDown=false,canReset=false,preset=false;
        if(active){
            const auto& list=itemLists[g];size_t total=list.order.size()+list.additions.size();
            canAdd=total<app::OverlayItemLimit(list.scope.kind);preset=canAdd&&list.scope.kind==app::OverlayProfileKind::Dial;
            canRemove=pos>=0&&size_t(pos)<total&&(list.scope.kind==app::OverlayProfileKind::Ark||total>1);
            canUp=pos>0&&size_t(pos)<list.order.size();
            canDown=pos>=0&&size_t(pos)+1<list.order.size();
            canReset=!list.Empty();
        }
        EnableWindow(itemAdd,canAdd);EnableWindow(itemRemove,canRemove);EnableWindow(itemUp,canUp);EnableWindow(itemDown,canDown);EnableWindow(itemReset,canReset);EnableWindow(itemPreset,preset);
    }
    void StageItemList(HWND owner,int operation){
        if(!input::DesktopGate{}.CanInteract())return;
        auto g=ItemGroupIndex();if(g<0||!before.overlayItems[g].listEditable)return;
        auto& list=itemLists[g];auto pos=SendMessageW(itemPick,CB_GETCURSEL,0,0);
        auto proposed=list;const auto total=list.order.size()+list.additions.size();
        if(operation==0){
            if(total>=app::OverlayItemLimit(list.scope.kind))return;
            int preset=list.scope.kind==app::OverlayProfileKind::Ark?0:int(SendMessageW(itemPreset,CB_GETCURSEL,0,0));
            proposed.additions.push_back(preset);pos=LRESULT(total);
        }else if(operation==4){
            proposed.order.clear();proposed.additions.clear();
            for(uint32_t i=0;i<proposed.originalCount;++i)proposed.order.push_back(i);
            pos=0;
        }else{
            if(pos<0||size_t(pos)>=total)return;
            const auto p=size_t(pos);
            if(operation==1){
                if(list.scope.kind==app::OverlayProfileKind::Dial&&total<=1)return;
                if(app::LifecycleMessageBox(owner,app::Tr(L"\u5220\u9664\u6b64\u6309\u94ae\u6216\u5de5\u5177\uff1f"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES||!input::DesktopGate{}.CanInteract())return;
                if(p<proposed.order.size())proposed.order.erase(proposed.order.begin()+p);
                else proposed.additions.erase(proposed.additions.begin()+(p-proposed.order.size()));
                if(p>=total-1)pos=total>1?LRESULT(total-2):-1;
            }else if(operation==2){
                if(p==0||p>=proposed.order.size())return;
                std::swap(proposed.order[p],proposed.order[p-1]);--pos;
            }else if(operation==3){
                if(p+1>=proposed.order.size())return;
                std::swap(proposed.order[p],proposed.order[p+1]);++pos;
            }else return;
        }
        if(!app::OverlayItemListEditValid(proposed))return;
        list=std::move(proposed);RefreshItemGroup(int(pos));
        SetWindowTextW(itemStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u4fdd\u5b58\u540e\u91cd\u65b0\u6253\u5f00\u7f16\u8f91\u65b0\u589e\u9879\u3002"));
    }
    HWND itemGroup{},itemPick{},itemField{},itemAction{},itemText{},itemApply{},itemStatus{};
    int ItemGroupIndex()const noexcept{
        auto n=SendMessageW(itemGroup,CB_GETCURSEL,0,0);
        if(n<0||size_t(n)>=before.overlayItems.size())return -1;
        const auto& scope=before.overlayItems[n].scope;
        for(const auto& p:overlayProfileEdits)if(p.remove&&p.kind==scope.kind&&p.index==scope.profile&&p.target==scope.target)return -1;
        return int(n);
    }
    int ItemIndex(int g)const noexcept{
        auto n=SendMessageW(itemPick,CB_GETCURSEL,0,0);
        if(g<0||n<0)return -1;
        auto index=SendMessageW(itemPick,CB_GETITEMDATA,n,0);
        return index>=0&&size_t(index)<before.overlayItems[g].items.size()?int(index):-1;
    }
    app::OverlayItemEdit* FindItemEdit(const app::OverlayItemScope& scope,uint32_t index){
        for(auto& e:itemEdits)if(e.scope==scope&&e.index==index)return &e;
        return nullptr;
    }
    void RefreshItemField(){
        const int g=ItemGroupIndex(),i=ItemIndex(g),field=int(SendMessageW(itemField,CB_GETCURSEL,0,0));
        SendMessageW(itemAction,CB_RESETCONTENT,0,0);SetWindowTextW(itemText,L"");
        EnableWindow(itemApply,FALSE);EnableWindow(itemAction,FALSE);EnableWindow(itemText,FALSE);
        SetWindowTextW(itemStatus,app::Tr(L"\u4fdd\u7559\u5f53\u524d\u503c"));
        if(g<0||i<0||field<0)return;
        const auto& group=before.overlayItems[g];const auto& f=group.items[i];
        const auto* e=FindItemEdit(group.scope,f.index);
        const bool ark=group.scope.kind==app::OverlayProfileKind::Ark;
        auto add=[&](const wchar_t* label,LPARAM data){
            auto n=SendMessageW(itemAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
            if(n>=0)SendMessageW(itemAction,CB_SETITEMDATA,n,data);
        };
        if(field==0){
            SetWindowTextW(itemText,e&&e->name?e->name->c_str():f.name.c_str());EnableWindow(itemText,TRUE);
        }else if(ark&&field==1){
            if(!f.pinned)return;
            bool value=e&&e->pinned?*e->pinned:*f.pinned;
            add(L"Off",0);add(L"On",1);SendMessageW(itemAction,CB_SETCURSEL,value?1:0,0);EnableWindow(itemAction,TRUE);
        }else if(!ark&&field>=2&&field<=3&&f.preset>0){
            size_t k=size_t(field-2);if(!f.rotation[k])return;
            bool value=e&&e->rotation[k]?*e->rotation[k]:*f.rotation[k];
            add(L"Off",0);add(L"On",1);SendMessageW(itemAction,CB_SETCURSEL,value?1:0,0);EnableWindow(itemAction,TRUE);
            SetWindowTextW(itemStatus,app::DialPresets[size_t(f.preset)]);EnableWindow(itemApply,TRUE);return;
        }else{
            const int k=ark?0:field-1;
            if(k<0||k>=3||!f.actions[k])return;
            const auto value=e&&e->actions[k]?*e->actions[k]:*f.actions[k];
            add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
            for(size_t j=0;j<app::BindingCommands.size();++j)
                if(app::BindingValueValid(app::EdgeBindingCount,{app::BindingMode::Builtin,int(j),{}}))add(app::BindingCommands[j].data(),LPARAM(j+2));
            const LPARAM choice=value.mode==app::BindingMode::Disabled?0:value.mode==app::BindingMode::Keyboard?1:value.command+2;
            for(LRESULT n=0;n<SendMessageW(itemAction,CB_GETCOUNT,0,0);++n)
                if(SendMessageW(itemAction,CB_GETITEMDATA,n,0)==choice){SendMessageW(itemAction,CB_SETCURSEL,n,0);break;}
            EnableWindow(itemAction,TRUE);EnableWindow(itemText,choice==1);
            if(choice==1)SetWindowTextW(itemText,app::FormatLauncherChord(value.keys).c_str());
        }
        EnableWindow(itemApply,TRUE);
        SetWindowTextW(itemStatus,app::Tr(L"\u4fee\u6539\u540e\u70b9\u51fb\u5e94\u7528\u914d\u7f6e\u3002"));
    }
    void RefreshItemPick(){
        SendMessageW(itemField,CB_RESETCONTENT,0,0);
        auto g=ItemGroupIndex(),i=ItemIndex(g);
        if(i>=0){
            bool ark=before.overlayItems[g].scope.kind==app::OverlayProfileKind::Ark;
            const wchar_t* labelsArk[]={L"Label",L"Pinned",L"Action"};
            const wchar_t* labelsDial[]={L"Name",L"Tap",L"Clockwise",L"CounterClockwise"};
            for(size_t k=0;k<(ark?3u:4u);++k)SendMessageW(itemField,CB_ADDSTRING,0,reinterpret_cast<LPARAM>((ark?labelsArk:labelsDial)[k]));
            SendMessageW(itemField,CB_SETCURSEL,0,0);
        }
        RefreshItemField();UpdateItemLifecycle();
    }
    void RefreshItemGroup(int selected=0){
        SendMessageW(itemPick,CB_RESETCONTENT,0,0);
        auto g=ItemGroupIndex();
        if(g>=0){
            const auto& group=before.overlayItems[g];
            auto add=[&](std::wstring label,LPARAM data){
                auto n=SendMessageW(itemPick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
                if(n<0||SendMessageW(itemPick,CB_SETITEMDATA,n,data)==CB_ERR){SendMessageW(itemPick,CB_RESETCONTENT,0,0);return false;}return true;
            };
            bool ok=true;
            if(group.listEditable){
                const auto& list=itemLists[g];
                for(auto index:list.order){
                    const auto& item=group.items[index];
                    auto* pending=FindItemEdit(group.scope,item.index);
                    auto label=std::to_wstring(index+1)+L" - "+(pending&&pending->name?*pending->name:item.name);
                    if(!add(std::move(label),LPARAM(index))){ok=false;break;}
                }
                if(ok)for(auto preset:list.additions){
                    auto label=std::wstring(app::Tr(L"\u65b0\u589e"))+L" - "+(group.scope.kind==app::OverlayProfileKind::Ark?L"New button":app::DialPresets[size_t(preset)]);
                    if(!add(std::move(label),-2)){ok=false;break;}
                }
            }else for(size_t i=0;i<group.items.size();++i){
                const auto& item=group.items[i];
                if(!add(std::to_wstring(item.index+1)+L" - "+item.name,LPARAM(i))){ok=false;break;}
            }
            if(ok)SendMessageW(itemPick,CB_SETCURSEL,selected,0);
        }
        RefreshItemPick();
    }
    void StageItem(){
        if(!input::DesktopGate{}.CanInteract())return;
        const int g=ItemGroupIndex(),i=ItemIndex(g),field=int(SendMessageW(itemField,CB_GETCURSEL,0,0));
        if(g<0||i<0||field<0||!IsWindowEnabled(itemApply))return;
        const auto& group=before.overlayItems[g];const auto& f=group.items[i];bool ark=group.scope.kind==app::OverlayProfileKind::Ark;
        auto* old=FindItemEdit(group.scope,f.index);
        app::OverlayItemEdit proposed=old?*old:app::OverlayItemEdit{group.scope,f.index};
        auto select=SendMessageW(itemAction,CB_GETCURSEL,0,0);
        auto data=select>=0?SendMessageW(itemAction,CB_GETITEMDATA,select,0):-1;
        if(field==0){
            auto text=ProfileText(itemText,ark?20:128);
            if(GetWindowTextLengthW(itemText)>(ark?20:128)||!app::LauncherPropertyText(text,ark?20:128,true))return;
            if(text==f.name)proposed.name.reset();else proposed.name=std::move(text);
        }else if(ark&&field==1){
            if(!f.pinned||(data!=0&&data!=1))return;
            if(bool(data)==*f.pinned)proposed.pinned.reset();else proposed.pinned=bool(data);
        }else if(!ark&&field>=2&&field<=3&&f.preset>0){
            size_t k=size_t(field-2);if(!f.rotation[k]||(data!=0&&data!=1))return;
            if(bool(data)==*f.rotation[k])proposed.rotation[k].reset();else proposed.rotation[k]=bool(data);
        }else{
            const int k=ark?0:field-1;if(k<0||k>=3||!f.actions[k])return;
            app::BindingValue value;
            if(data==1){
                auto parsed=app::ParseLauncherChord(ProfileText(itemText,512));
                if(!parsed){SetWindowTextW(itemStatus,app::Tr(L"\u65e0\u6548\u7684\u7ec4\u5408\u952e\uff0c\u4f8b\u5982 Ctrl + Shift + S"));return;}
                value.mode=app::BindingMode::Keyboard;value.keys=std::move(*parsed);
            }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){value.mode=app::BindingMode::Builtin;value.command=int(data-2);}
            else if(data!=0)return;
            if(!app::BindingValueValid(app::EdgeBindingCount,value))return;
            if(value==*f.actions[k])proposed.actions[k].reset();else proposed.actions[k]=std::move(value);
        }
        if(!app::OverlayItemEditValid(proposed))return;
        if(old)*old=std::move(proposed);
        else if(itemEdits.size()<1024)itemEdits.push_back(std::move(proposed));
        SetWindowTextW(itemStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    std::vector<std::optional<app::OverlayProfileEdit>> removedOverlayEdits;
    std::vector<app::OverlayProfileAdd> overlayAdds;
    HWND overlayManage{},overlayName{},overlayTarget{},overlaySaveName{},overlayRemove{},overlayAdd{},overlayBrowse{},overlayManageStatus{};
    int OverlayManageSelection()const noexcept{
        auto n=SendMessageW(overlayManage,CB_GETCURSEL,0,0);
        return n>=0&&size_t(n)<3+before.overlayProfiles.size()?int(n):-1;
    }
    void RefreshOverlayManager(){
        auto n=OverlayManageSelection();auto i=n-3;bool existing=i>=0,adding=n>=0&&n<3;
        bool removed=existing&&overlayProfileEdits[i].remove;
        SetWindowTextW(overlayName,existing?overlayProfileEdits[i].name.value_or(before.overlayProfiles[i].name).c_str():L"");
        SetWindowTextW(overlayTarget,existing?before.overlayProfiles[i].target.c_str():L"");
        EnableWindow(overlayName,adding||(existing&&!removed));EnableWindow(overlayTarget,adding);EnableWindow(overlayBrowse,adding);
        EnableWindow(overlaySaveName,existing&&!removed);EnableWindow(overlayRemove,existing);EnableWindow(overlayAdd,adding);
        SetWindowTextW(overlayRemove,app::Tr(removed?L"\u64a4\u9500\u5220\u9664":L"\u5220\u9664"));
        SetWindowTextW(overlayManageStatus,app::Tr(removed?L"\u5df2\u6682\u5b58\u5220\u9664\uff0c\u4fdd\u5b58\u540e\u751f\u6548\u3002":existing?L"\u4fee\u6539\u540e\u70b9\u51fb\u5e94\u7528\u914d\u7f6e\u3002":L"\u65b0\u589e\u6a21\u5757\u914d\u7f6e\u5c06\u590d\u5236\u9ed8\u8ba4\u914d\u7f6e\uff0c\u4fdd\u5b58\u540e\u91cd\u65b0\u6253\u5f00\u7f16\u8f91\u3002"));
    }
    void RenameOverlay(){
        auto i=OverlayManageSelection()-3;
        if(i<0||overlayProfileEdits[i].remove||!input::DesktopGate{}.CanInteract())return;
        auto name=ProfileText(overlayName,256);
        if(!app::LauncherPropertyText(name,256,false)){SetWindowTextW(overlayManageStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
        if(name==before.overlayProfiles[i].name)overlayProfileEdits[i].name.reset();else overlayProfileEdits[i].name=std::move(name);
        SetWindowTextW(overlayManageStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    void RemoveOverlay(HWND owner){
        auto i=OverlayManageSelection()-3;
        if(i<0||!input::DesktopGate{}.CanInteract())return;
        auto& pending=overlayProfileEdits[i];
        if(pending.remove){
            if(removedOverlayEdits[i])pending=std::move(*removedOverlayEdits[i]);else pending.remove=false;
            removedOverlayEdits[i].reset();
        }else{
            if(app::LifecycleMessageBox(owner,app::Tr(L"\u5220\u9664\u6b64\u5e94\u7528\u4e13\u5c5e\u914d\u7f6e\uff1f\u4e0d\u4f1a\u5220\u9664\u5e94\u7528\u672c\u8eab\u3002"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES||!input::DesktopGate{}.CanInteract())return;
            removedOverlayEdits[i]=pending;
            pending=app::OverlayProfileEdit{pending.kind,pending.index,pending.target};pending.remove=true;
        }
        RefreshOverlayManager();RefreshOverlayProfile();RefreshItemGroup();
    }
    void AddOverlay(){
        auto n=OverlayManageSelection();if(n<0||n>=3||!input::DesktopGate{}.CanInteract())return;
        app::OverlayProfileAdd a{app::OverlayProfileKind(n),ProfileText(overlayName,256),ProfileText(overlayTarget,32767)};
        if(!app::OverlayProfileAddValid(a)){SetWindowTextW(overlayManageStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
        bool duplicate=false;
        for(size_t i=0;i<before.overlayProfiles.size();++i)
            if(!overlayProfileEdits[i].remove&&before.overlayProfiles[i].kind==a.kind&&input::MatchTarget(before.overlayProfiles[i].target,{a.target}))duplicate=true;
        for(const auto& staged:overlayAdds)if(staged.kind==a.kind&&input::MatchTarget(staged.target,{a.target}))duplicate=true;
        if(duplicate){SetWindowTextW(overlayManageStatus,app::Tr(L"\u91cd\u590d\u7684\u5e94\u7528\u914d\u7f6e\u3002"));return;}
        if(overlayAdds.size()>=384)return;
        overlayAdds.push_back(std::move(a));SetWindowTextW(overlayName,L"");SetWindowTextW(overlayTarget,L"");
        SetWindowTextW(overlayManageStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    HWND overlayPick{},overlayField{},overlayAction{},overlayValue{},overlayApply{},overlayStatus{};
    int OverlaySelection()const noexcept{
        auto n=SendMessageW(overlayPick,CB_GETCURSEL,0,0);
        return n>=0&&size_t(n)<before.overlayProfiles.size()&&!overlayProfileEdits[n].remove?int(n):-1;
    }
    int OverlayFieldSelection()const noexcept{
        auto n=SendMessageW(overlayField,CB_GETCURSEL,0,0);
        return n>=0&&n<13?int(n):-1;
    }
    void RefreshOverlayField(){
        const int p=OverlaySelection(),i=OverlayFieldSelection();
        SendMessageW(overlayAction,CB_RESETCONTENT,0,0);SetWindowTextW(overlayValue,L"");
        EnableWindow(overlayApply,FALSE);EnableWindow(overlayAction,FALSE);EnableWindow(overlayValue,FALSE);
        if(p<0||i<0)return;
        const auto& f=before.overlayProfiles[p];auto& e=overlayProfileEdits[p];
        if(f.kind==app::OverlayProfileKind::Ball){
            if(!f.actions[i]){
                SetWindowTextW(overlayStatus,app::Tr(L"\u65e7\u7248\u6216\u4e0d\u652f\u6301\u7684\u7ed1\u5b9a\uff0c\u4fdd\u7559\u539f\u503c\u3002"));return;
            }
            const auto v=e.actions[i].value_or(*f.actions[i]);
            auto add=[&](const wchar_t* label,LPARAM data){
                auto n=SendMessageW(overlayAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
                if(n>=0)SendMessageW(overlayAction,CB_SETITEMDATA,n,data);
            };
            add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
            for(size_t k=0;k<app::BindingCommands.size();++k)
                if(app::BindingValueValid(app::EdgeBindingCount,{app::BindingMode::Builtin,int(k),{}}))add(app::BindingCommands[k].data(),LPARAM(k+2));
            const LPARAM choice=v.mode==app::BindingMode::Disabled?0:v.mode==app::BindingMode::Keyboard?1:v.command+2;
            for(LRESULT n=0;n<SendMessageW(overlayAction,CB_GETCOUNT,0,0);++n)
                if(SendMessageW(overlayAction,CB_GETITEMDATA,n,0)==choice){SendMessageW(overlayAction,CB_SETCURSEL,n,0);break;}
            EnableWindow(overlayAction,TRUE);EnableWindow(overlayValue,choice==1);
            if(choice==1)SetWindowTextW(overlayValue,app::FormatLauncherChord(v.keys).c_str());
        }else{
            if(i>=8||f.options[i]<0){SetWindowTextW(overlayStatus,app::Tr(L"\u4fdd\u7559\u5f53\u524d\u503c"));return;}
            const auto& spec=(f.kind==app::OverlayProfileKind::Ark?app::ArkProfileSpecs:app::DialProfileSpecs)[i];
            auto value=e.options[i].value_or(f.options[i]);
            SetWindowTextW(overlayValue,std::to_wstring(value).c_str());EnableWindow(overlayValue,TRUE);
            auto note=std::to_wstring(spec.min)+L" - "+std::to_wstring(spec.max);
            if(spec.boolean)note+=L" (0 = Off, 1 = On)";
            SetWindowTextW(overlayStatus,note.c_str());
            EnableWindow(overlayApply,TRUE);return;
        }
        EnableWindow(overlayApply,TRUE);
        SetWindowTextW(overlayStatus,app::Tr(L"\u9009\u62e9\u52a8\u4f5c\u540e\u70b9\u51fb\u5e94\u7528\u7ed1\u5b9a\u3002"));
    }
    void RefreshOverlayProfile(){
        SendMessageW(overlayField,CB_RESETCONTENT,0,0);
        auto p=OverlaySelection();if(p<0){RefreshOverlayField();return;}
        const auto& f=before.overlayProfiles[p];
        constexpr const wchar_t* ball[]{L"Wheel: Up",L"Wheel: Up-right",L"Wheel: Right",L"Wheel: Down-right",L"Wheel: Down",L"Wheel: Down-left",L"Wheel: Left",L"Wheel: Up-left",L"Tap",L"Double tap",L"Triple tap",L"Drag",L"Hold"};
        constexpr const wchar_t* ark[]{L"Enabled (0/1)",L"Mouse (0/1)",L"Shake to close (0/1)",L"Size",L"Opacity (%)",L"Idle opacity (%)",L"Idle time (ms)",L"Hold (ms)"};
        constexpr const wchar_t* dial[]{L"Size",L"Sensitivity (%)",L"Opacity (%)",L"Idle opacity (%)",L"Idle time (ms)",L"Hold (ms)",L"Mouse (0/1)",L"Rotation sound (0/1)"};
        const wchar_t* const* labels=f.kind==app::OverlayProfileKind::Ball?ball:f.kind==app::OverlayProfileKind::Ark?ark:dial;
        const size_t n=f.kind==app::OverlayProfileKind::Ball?13:8;
        for(size_t i=0;i<n;++i)SendMessageW(overlayField,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(labels[i]));
        SendMessageW(overlayField,CB_SETCURSEL,0,0);RefreshOverlayField();
    }
    void StageOverlayProfile(){
        if(!input::DesktopGate{}.CanInteract())return;
        auto p=OverlaySelection(),i=OverlayFieldSelection();if(p<0||i<0)return;
        auto& f=before.overlayProfiles[p];auto& e=overlayProfileEdits[p];
        if(f.kind==app::OverlayProfileKind::Ball){
            if(!f.actions[i])return;
            auto choice=SendMessageW(overlayAction,CB_GETCURSEL,0,0);if(choice<0)return;
            auto data=SendMessageW(overlayAction,CB_GETITEMDATA,choice,0);
            app::BindingValue value;
            if(data==1){
                auto parsed=app::ParseLauncherChord(ProfileText(overlayValue,512));
                if(!parsed){SetWindowTextW(overlayStatus,app::Tr(L"\u65e0\u6548\u7684\u7ec4\u5408\u952e\uff0c\u4f8b\u5982 Ctrl + Shift + S"));return;}
                value.mode=app::BindingMode::Keyboard;value.keys=std::move(*parsed);
            }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){value.mode=app::BindingMode::Builtin;value.command=int(data-2);}
            else if(data!=0)return;
            if(!app::BindingValueValid(app::EdgeBindingCount,value))return;
            if(value==*f.actions[i])e.actions[i].reset();else e.actions[i]=std::move(value);
        }else{
            if(i>=8||f.options[i]<0)return;
            const auto& spec=(f.kind==app::OverlayProfileKind::Ark?app::ArkProfileSpecs:app::DialProfileSpecs)[i];
            auto value=ReadInt(overlayValue,spec.min,spec.max);
            if(!value){SetWindowTextW(overlayStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
            if(*value==f.options[i])e.options[i].reset();else e.options[i]=*value;
        }
        SetWindowTextW(overlayStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    std::vector<std::optional<app::GestureProfileEdit>> removedProfileEdits;
    HWND profilePick{},profileName{},profileTarget{},profileStage{},profileRemove{},profileAdd{},profileStatus{};
    std::array<HWND,app::ProfileOptionSpecs.size()> profileOptions{};
    std::vector<app::GestureProfileAdd> profileAdds;
    int ProfileSelection()const noexcept{
        const auto i=SendMessageW(profilePick,CB_GETCURSEL,0,0);
        return i>0&&size_t(i)<=before.gestureProfiles.size()?int(i-1):-1;
    }
    static std::wstring ProfileText(HWND field,size_t limit){
        const auto n=GetWindowTextLengthW(field);
        if(n<0||size_t(n)>limit)return {};
        std::wstring value(size_t(n)+1,L'\0');GetWindowTextW(field,value.data(),int(value.size()));
        value.resize(size_t(n));return value;
    }
    void RefreshProfileManager(){
        const auto i=ProfileSelection();const bool existing=i>=0;
        const bool removed=existing&&profileEdits[i].remove;
        SetWindowTextW(profileName,existing?profileEdits[i].name.value_or(before.gestureProfiles[i].name).c_str():L"");
        SetWindowTextW(profileTarget,existing?before.gestureProfiles[i].target.c_str():L"");
        EnableWindow(profileName,!removed);EnableWindow(profileTarget,!existing);
        EnableWindow(profileStage,existing&&!removed);EnableWindow(profileRemove,existing);
        SetWindowTextW(profileRemove,app::Tr(removed?L"\u64a4\u9500\u5220\u9664":L"\u5220\u9664"));
        EnableWindow(profileAdd,!existing);
        for(size_t k=0;k<profileOptions.size();++k){
            const auto& spec=app::ProfileOptionSpecs[k];
            int value=existing?profileEdits[i].options[k].value_or(before.gestureProfiles[i].options[k]):-1;
            EnableWindow(profileOptions[k],existing&&!removed&&value>=0);
            if(spec.boolean)SendMessageW(profileOptions[k],BM_SETCHECK,value==1?BST_CHECKED:BST_UNCHECKED,0);
            else SetWindowTextW(profileOptions[k],value<0?L"":std::to_wstring(value).c_str());
        }
        SetWindowTextW(profileStatus,app::Tr(removed?L"\u5df2\u6682\u5b58\u5220\u9664\uff0c\u4fdd\u5b58\u540e\u751f\u6548\u3002":existing?L"\u4fee\u6539\u540e\u70b9\u51fb\u5e94\u7528\u914d\u7f6e\u3002":L"\u65b0\u589e\u914d\u7f6e\u5c06\u590d\u5236\u5168\u5c40\u624b\u52bf\uff0c\u4fdd\u5b58\u540e\u91cd\u65b0\u6253\u5f00\u7f16\u8f91\u3002"));
    }
    void StageProfile(){
        const auto i=ProfileSelection();
        if(!input::DesktopGate{}.CanInteract()||i<0||profileEdits[i].remove)return;
        auto& original=before.gestureProfiles[i];auto proposed=profileEdits[i];
        auto name=ProfileText(profileName,256);
        if(name!=original.name&&!app::LauncherPropertyText(name,256,false)){SetWindowTextW(profileStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
        if(name==original.name)proposed.name.reset();else proposed.name=std::move(name);
        for(size_t k=0;k<profileOptions.size();++k){
            if(original.options[k]<0)continue;
            const auto& spec=app::ProfileOptionSpecs[k];
            auto value=spec.boolean?std::optional<int>(SendMessageW(profileOptions[k],BM_GETCHECK,0,0)==BST_CHECKED?1:0):ReadInt(profileOptions[k],spec.min,spec.max);
            if(!value){SetWindowTextW(profileStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
            if(*value==original.options[k])proposed.options[k].reset();else proposed.options[k]=*value;
        }
        profileEdits[i]=std::move(proposed);
        SetWindowTextW(profileStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    void ToggleRemoveProfile(HWND owner){
        const auto i=ProfileSelection();if(i<0||!input::DesktopGate{}.CanInteract())return;
        auto& pending=profileEdits[i];
        if(pending.remove){
            if(removedProfileEdits[i])pending=std::move(*removedProfileEdits[i]);
            else pending.remove=false;
            removedProfileEdits[i].reset();
        }
        else{
            if(app::LifecycleMessageBox(owner,app::Tr(L"\u5220\u9664\u6b64\u5e94\u7528\u4e13\u5c5e\u914d\u7f6e\uff1f\u4e0d\u4f1a\u5220\u9664\u5e94\u7528\u672c\u8eab\u3002"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES||!input::DesktopGate{}.CanInteract())return;
            removedProfileEdits[i]=pending;
            pending=app::GestureProfileEdit{pending.index,pending.target};pending.remove=true;
        }
        RefreshProfileManager();RefreshProfile();
    }
    void StageAddProfile(){
        if(!input::DesktopGate{}.CanInteract()||SendMessageW(profilePick,CB_GETCURSEL,0,0)!=0)return;
        app::GestureProfileAdd add{ProfileText(profileName,256),ProfileText(profileTarget,32767)};
        if(!app::GestureProfileAddValid(add)){SetWindowTextW(profileStatus,app::Tr(L"\u65e0\u6548\u7684\u914d\u7f6e\u540d\u79f0\u6216\u53c2\u6570\u3002"));return;}
        for(size_t i=0;i<before.gestureProfiles.size();++i)
            if(!profileEdits[i].remove&&input::MatchTarget(before.gestureProfiles[i].target,{add.target})){
                SetWindowTextW(profileStatus,app::Tr(L"\u91cd\u590d\u7684\u5e94\u7528\u914d\u7f6e\u3002"));return;
            }
        for(const auto& a:profileAdds)if(input::MatchTarget(a.target,{add.target})){
            SetWindowTextW(profileStatus,app::Tr(L"\u91cd\u590d\u7684\u5e94\u7528\u914d\u7f6e\u3002"));return;
        }
        if(profileAdds.size()>=128)return;
        profileAdds.push_back(std::move(add));SetWindowTextW(profileName,L"");SetWindowTextW(profileTarget,L"");
        SetWindowTextW(profileStatus,app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"));
    }
    bool BindingScopeValid()const noexcept{
        const auto index=SendMessageW(bindingScope,CB_GETCURSEL,0,0);
        return index>=0&&size_t(index)<=before.gestureProfiles.size()&&(index==0||!profileEdits[size_t(index)-1].remove);
    }
    size_t BindingScope()const noexcept{
        auto index=SendMessageW(bindingScope,CB_GETCURSEL,0,0);
        return index>0&&size_t(index)<=before.gestureProfiles.size()?size_t(index):0;
    }
    const auto& OriginalBindings()const noexcept{
        auto scope=BindingScope();
        return scope?before.gestureProfiles[scope-1].bindings:before.bindings;
    }
    auto& PendingBindings()noexcept{
        auto scope=BindingScope();
        return scope?profileEdits[scope-1].bindings:pendingBindings;
    }
    void RefreshProfile(){
        auto scope=BindingScope();
        const bool editable=BindingScopeValid()&&scope&&before.gestureProfiles[scope-1].enabled.has_value();
        EnableWindow(profileEnabled,editable);
        bool value=false;
        if(editable)value=profileEdits[scope-1].enabled.value_or(*before.gestureProfiles[scope-1].enabled);
        SendMessageW(profileEnabled,BM_SETCHECK,value?BST_CHECKED:BST_UNCHECKED,0);
        if(scope)SendMessageW(bindingSlot,CB_SETCURSEL,app::EdgeBindingCount,0);
        RefreshBinding();
    }
    void StageProfileEnabled(){
        auto scope=BindingScope();
        if(!BindingScopeValid()||!scope||!before.gestureProfiles[scope-1].enabled||!input::DesktopGate{}.CanInteract())return;
        bool value=SendMessageW(profileEnabled,BM_GETCHECK,0,0)==BST_CHECKED;
        if(value==*before.gestureProfiles[scope-1].enabled)profileEdits[scope-1].enabled.reset();
        else profileEdits[scope-1].enabled=value;
    }
    std::array<HWND,5> regionOpacity{};
    std::array<std::optional<app::BindingValue>,app::BindingSlotCount> pendingBindings{};
    void RefreshBinding(){
        const auto slot=SendMessageW(bindingSlot,CB_GETCURSEL,0,0);
        SendMessageW(bindingAction,CB_RESETCONTENT,0,0);
        SetWindowTextW(bindingKeys,L"");
        if(!BindingScopeValid()||slot<0||size_t(slot)>=app::BindingSlotCount||!OriginalBindings()[size_t(slot)]){
            EnableWindow(bindingAction,FALSE);EnableWindow(bindingKeys,FALSE);EnableWindow(bindingApply,FALSE);
            SetWindowTextW(bindingStatus,app::Tr(L"\u65e7\u7248\u6216\u4e0d\u652f\u6301\u7684\u7ed1\u5b9a\uff0c\u4fdd\u7559\u539f\u503c\u3002"));return;
        }
        const auto& value=PendingBindings()[size_t(slot)]?*PendingBindings()[size_t(slot)]:*OriginalBindings()[size_t(slot)];
        auto add=[&](const wchar_t* label,LPARAM data){
            auto index=SendMessageW(bindingAction,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
            if(index>=0)SendMessageW(bindingAction,CB_SETITEMDATA,index,data);
        };
        add(app::Tr(L"\u7981\u7528"),0);add(app::Tr(L"\u952e\u76d8\u7ec4\u5408\u952e"),1);
        for(size_t i=0;i<app::BindingCommands.size();++i)
            if(app::BindingValueValid(size_t(slot),{app::BindingMode::Builtin,int(i),{}}))
                add(app::BindingCommands[i].data(),LPARAM(i+2));
        LPARAM choice=value.mode==app::BindingMode::Disabled?0:value.mode==app::BindingMode::Keyboard?1:value.command+2;
        const auto count=SendMessageW(bindingAction,CB_GETCOUNT,0,0);
        for(LRESULT i=0;i<count;++i)if(SendMessageW(bindingAction,CB_GETITEMDATA,i,0)==choice){SendMessageW(bindingAction,CB_SETCURSEL,i,0);break;}
        EnableWindow(bindingAction,TRUE);EnableWindow(bindingKeys,choice==1);EnableWindow(bindingApply,TRUE);
        if(choice==1)SetWindowTextW(bindingKeys,app::FormatLauncherChord(value.keys).c_str());
        SetWindowTextW(bindingStatus,PendingBindings()[size_t(slot)]?app::Tr(L"\u5df2\u6682\u5b58\uff0c\u8bf7\u70b9\u51fb\u4fdd\u5b58\u3002"):app::Tr(L"\u9009\u62e9\u52a8\u4f5c\u540e\u70b9\u51fb\u5e94\u7528\u7ed1\u5b9a\u3002"));
    }
    void StageBinding(){
        if(!input::DesktopGate{}.CanInteract())return;
        auto slot=SendMessageW(bindingSlot,CB_GETCURSEL,0,0),choice=SendMessageW(bindingAction,CB_GETCURSEL,0,0);
        if(!BindingScopeValid()||slot<0||size_t(slot)>=app::BindingSlotCount||!OriginalBindings()[size_t(slot)]||choice<0)return;
        auto data=SendMessageW(bindingAction,CB_GETITEMDATA,choice,0);
        app::BindingValue value;
        if(data==1){
            wchar_t text[513]{};GetWindowTextW(bindingKeys,text,513);
            auto parsed=app::ParseLauncherChord(text);
            if(!parsed){SetWindowTextW(bindingStatus,app::Tr(L"\u65e0\u6548\u7684\u7ec4\u5408\u952e\uff0c\u4f8b\u5982 Ctrl + Shift + S"));return;}
            value.mode=app::BindingMode::Keyboard;value.keys=std::move(*parsed);
        }else if(data>=2&&data<LPARAM(app::BindingCommands.size()+2)){value.mode=app::BindingMode::Builtin;value.command=int(data-2);}
        else if(data!=0)return;
        if(!app::BindingValueValid(size_t(slot),value))return;
        if(value==*OriginalBindings()[size_t(slot)])PendingBindings()[size_t(slot)].reset();
        else PendingBindings()[size_t(slot)]=std::move(value);
        RefreshBinding();
    }
    int page{};
    static int OverlayPage(size_t i)noexcept{return i==app::TabletOnlyIndex?0:i<4?4:i<12?5:i<17?6:7;}
    static int OverlayRow(size_t i)noexcept{return i==app::TabletOnlyIndex?3:int(i)-(i<4?0:i<12?4:i<17?12:17);}
    void SelectPage(int value){
        if(value<0||value>=int(pages.size()))return;
        if(value!=page&&shapeCanvas){CancelShapeCapture();if(value==16)RefreshShape();}
        page=value;
        if(navigation)SendMessageW(navigation,CB_SETCURSEL,value,0);
        for(size_t i=0;i<pages.size();++i)for(auto control:pages[i])ShowWindow(control,int(i)==page?SW_SHOW:SW_HIDE);
        SetWindowTextW(error,L"");
    }
    static std::optional<int> ReadInt(HWND field,int lo,int hi){
        wchar_t text[16]{};GetWindowTextW(field,text,16);
        std::wstring_view digits(text);
        if(digits.empty()||digits.size()>5)return {};
        int value{};for(auto c:digits){if(c<L'0'||c>L'9')return {};value=value*10+(c-L'0');}
        if(value<lo||value>hi)return {};return value;
    }
    bool Save(){
        if(!input::DesktopGate{}.CanInteract())return false;
        auto lang=int(SendMessageW(language,CB_GETCURSEL,0,0));
        auto mat=int(SendMessageW(material,CB_GETCURSEL,0,0));
        wchar_t text[16]{};GetWindowTextW(scale,text,16);
        std::wstring_view digits(text);
        int percent{};
        bool valid=!digits.empty()&&digits.size()<=3;
        for(auto c:digits){if(c<L'0'||c>L'9'){valid=false;break;}percent=percent*10+(c-L'0');}
        if(!valid||percent<50||percent>300||lang==CB_ERR||mat==CB_ERR){
            SelectPage(lang==CB_ERR?0:1);SetWindowTextW(error,app::Tr(L"\u8bf7\u8f93\u516550\u81f3300\u7684\u6574\u6570\u7f29\u653e\u767e\u5206\u6bd4\u3002"));return false;
        }
        app::NativeSettingsEdit proposed;
        if(lang!=before.language&&size_t(lang)<app::SettingsLanguages.size())proposed.language=lang;
        if(mat!=before.material&&size_t(mat)<app::SettingsMaterials.size())proposed.material=mat;
        if(percent!=before.scalePercent)proposed.scalePercent=percent;
        auto r=ReadInt(radius,0,64);
        if(!r){SelectPage(1);SetWindowTextW(error,app::Tr(L"\u8bf7\u68c0\u67e5\u5706\u89d2\u534a\u5f84\u3002"));return false;}
        if(*r!=before.radius)proposed.radius=*r;
        for(size_t i=0;i<glass.size();++i){
            auto value=ReadInt(glass[i],0,app::NativeGlassSpecs[i].maximum);
            if(!value){SelectPage(2);SetWindowTextW(error,app::Tr(L"\u8bf7\u68c0\u67e5\u73bb\u7483\u53c2\u6570\u8303\u56f4\u3002"));return false;}
            if(*value!=before.glass[i])proposed.glass[i]=*value;
        }
        wchar_t color[16]{};GetWindowTextW(tint,color,16);
        if(!app::NativeTintValid(color)){SelectPage(2);SetWindowTextW(error,app::Tr(L"\u989c\u8272\u683c\u5f0f\u5fc5\u987b\u4e3a #RRGGBB\u3002"));return false;}
        if(before.tint!=color)proposed.tint=std::wstring(color);
        const auto stage=int(SendMessageW(stageMaterial,CB_GETCURSEL,0,0));
        if(stage==CB_ERR){SelectPage(3);return false;}
        if(stage!=before.stageMaterial&&size_t(stage)<app::SettingsMaterials.size())proposed.stageMaterial=stage;
        const auto global=int(SendMessageW(globalMaterial,CB_GETCURSEL,0,0));
        if(global==CB_ERR){SelectPage(18);return false;}
        // Global combo omits inherit, so its index is one below the persisted choice.
        if(global+1!=before.globalMaterial&&global>=0&&size_t(global+1)<app::SettingsMaterials.size())proposed.globalMaterial=global+1;
        for(size_t i=0;i<overlayMaterials.size();++i){
            const auto selected=int(SendMessageW(overlayMaterials[i],CB_GETCURSEL,0,0));
            if(selected==CB_ERR){SelectPage(18);return false;}
            if(selected!=before.overlayMaterials[i]&&selected>=0&&size_t(selected)<app::SettingsMaterials.size())proposed.overlayMaterials[i]=selected;
        }
        for(size_t i=0;i<overlays.size();++i){
            if(before.overlays[i]<0)continue;
            const auto& spec=app::NativeOverlaySpecs[i];
            auto value=spec.boolean?std::optional<int>(SendMessageW(overlays[i],BM_GETCHECK,0,0)==BST_CHECKED?1:0):ReadInt(overlays[i],spec.minimum,spec.maximum);
            if(!value){SelectPage(OverlayPage(i));SetWindowTextW(error,app::Tr(L"\u8bf7\u68c0\u67e5\u6a21\u5757\u53c2\u6570\u8303\u56f4\u3002"));return false;}
            if(*value!=before.overlays[i])proposed.overlays[i]=*value;
        }
        for(size_t i=0;i<regionOpacity.size();++i){
            if(before.regionOpacity[i]<0)continue;
            auto value=ReadInt(regionOpacity[i],0,100);
            if(!value){SelectPage(9);SetWindowTextW(error,app::Tr(L"\u8bf7\u68c0\u67e5\u6a21\u5757\u53c2\u6570\u8303\u56f4\u3002"));return false;}
            if(*value!=before.regionOpacity[i])proposed.regionOpacity[i]=*value;
        }
        proposed.bindings=pendingBindings;
        proposed.gestureAdds=profileAdds;
        for(const auto& shape:shapePending)if(shape&&!shape->Empty()&&ShapeScopeAvailable(shape->scope))proposed.customGestures.push_back(*shape);
        for(const auto& p:overlayProfileEdits)if(!p.Empty())proposed.overlayProfiles.push_back(p);
        proposed.overlayAdds=overlayAdds;
        proposed.tabletBindings=tabletPending;
        if(before.physicalOrder&&(physicalList.order!=*before.physicalOrder||!physicalList.additions.empty()))proposed.physicalList=physicalList;
        for(const auto& p:physicalPending)if(!p.Empty()){
            bool removed=proposed.physicalList&&std::find(before.physicalOrder->begin(),before.physicalOrder->end(),p.index)!=before.physicalOrder->end()&&std::find(physicalList.order.begin(),physicalList.order.end(),p.index)==physicalList.order.end();
            if(!removed)proposed.physicalBindings.push_back(p);
        }
        for(const auto& item:itemEdits)if(!item.Empty()){
            bool removed=false;for(const auto& p:overlayProfileEdits)if(p.remove&&p.kind==item.scope.kind&&p.index==item.scope.profile&&p.target==item.scope.target)removed=true;
            for(const auto& list:itemLists)if(list.scope==item.scope&&!list.Empty()&&std::find(list.order.begin(),list.order.end(),item.index)==list.order.end())removed=true;
            if(!removed)proposed.overlayItems.push_back(item);
        }
        for(const auto& list:itemLists)if(!list.Empty()){
            bool removed=false;for(const auto& p:overlayProfileEdits)if(p.remove&&p.kind==list.scope.kind&&p.index==list.scope.profile&&p.target==list.scope.target)removed=true;
            if(!removed)proposed.overlayItemLists.push_back(list);
        }
        for(const auto& profile:profileEdits)if(!profile.Empty())proposed.gestureProfiles.push_back(profile);
        if(!app::NativeSettingsEditValid(proposed))return false;
        edit=proposed;return true;
    }
};
inline INT_PTR CALLBACK NativeSettingsProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto* d=reinterpret_cast<NativeSettingsDialog*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if(msg==WM_INITDIALOG){
        d=reinterpret_cast<NativeSettingsDialog*>(lp);SetWindowLongPtrW(hwnd,DWLP_USER,reinterpret_cast<LONG_PTR>(d));
        using app::Tr;
        SetWindowTextW(hwnd,Tr(L"TouchToys - \u539f\u751f\u8bbe\u7f6e"));
        auto control=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id,int x,int y,int w,int h){
            RECT r{x,y,x+w,y+h};MapDialogRect(hwnd,&r);
            auto child=CreateWindowW(cls,label,WS_CHILD|WS_VISIBLE|style,r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,reinterpret_cast<HMENU>(INT_PTR(id)),nullptr,nullptr);
            if(child)SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
            return child;
        };
        auto pageControl=[&](int page,const wchar_t* cls,const wchar_t* text,DWORD style,int id,int x,int y,int w,int h){
            auto child=control(cls,text,style,id,x,y,w,h);
            if(child)d->pages[size_t(page)].push_back(child);
            return child;
        };
        d->navigation=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,301,8,8,270,120);
        if(!d->navigation){EndDialog(hwnd,IDCANCEL);return TRUE;}
        const wchar_t* categories[]={L"\u5e38\u89c4",L"\u63a7\u5236\u4e2d\u5fc3",L"\u5916\u89c2",L"\u53f0\u524d\u8c03\u5ea6",L"\u5706\u7403\u4e0e\u65b9\u821f",L"\u89e6\u63a7\u677f\u3001Dial \u548c\u624b\u67c4",L"\u5168\u5c40\u624b\u52bf",L"\u5c4f\u5e55\u8fb9\u7f18\u624b\u52bf",L"\u52a8\u4f5c\u7ed1\u5b9a",L"\u8fb9\u7f18\u533a\u57df\u4e0d\u900f\u660e\u5ea6",L"\u5e94\u7528\u4e13\u5c5e\u914d\u7f6e",L"\u60ac\u6d6e\u6a21\u5757\u4e13\u5c5e\u914d\u7f6e",L"\u60ac\u6d6e\u914d\u7f6e\u7ba1\u7406",L"\u65b9\u821f\u6309\u94ae\u4e0e Dial \u5de5\u5177",L"\u5e73\u677f\u5b9e\u4f53\u6309\u952e",L"\u5916\u63a5\u8f93\u5165\u7ed1\u5b9a",L"\u81ea\u5b9a\u4e49\u624b\u52bf\u8f68\u8ff9",L"\u5907\u4efd\u4e0e\u6062\u590d",L"\u5168\u5c40\u4e0e\u60ac\u6d6e\u6750\u8d28"};
        for(auto category:categories)if(SendMessageW(d->navigation,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(Tr(category)))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        pageControl(0,L"STATIC",Tr(L"\u8bed\u8a00"),0,201,8,40,270,12);
        d->language=pageControl(0,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,101,8,54,270,140);
        pageControl(1,L"STATIC",Tr(L"\u63a7\u5236\u4e2d\u5fc3\u7f29\u653e (%)"),0,202,8,40,270,12);
        auto scaleText=std::to_wstring(d->before.scalePercent);
        d->scale=pageControl(1,L"EDIT",scaleText.c_str(),WS_TABSTOP|WS_BORDER|ES_NUMBER,102,8,54,270,15);
        pageControl(1,L"STATIC",Tr(L"\u63a7\u5236\u4e2d\u5fc3\u6750\u8d28"),0,203,8,79,270,12);
        d->material=pageControl(1,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,103,8,93,270,110);
        pageControl(1,L"STATIC",Tr(L"\u5706\u89d2\u534a\u5f84 (0-64 DIP)"),0,209,8,118,270,12);
        auto radiusText=std::to_wstring(d->before.radius);
        d->radius=pageControl(1,L"EDIT",radiusText.c_str(),WS_TABSTOP|WS_BORDER|ES_NUMBER,109,8,132,270,15);
        const wchar_t* glassLabels[]={
            L"\u6a21\u7cca\u7ea7\u522b (0-500)",L"\u6a21\u7cca\u6df7\u5408 (0-100%)",L"\u6298\u5c04 (0-48 DIP)",
            L"\u8272\u6563 (0-50%)",L"\u900f\u660e\u5ea6 (0-100%)",L"\u9ad8\u5149 (0-100%)",L"\u9634\u5f71 (0-100%)"
        };
        static_assert(std::size(glassLabels)==app::NativeGlassSpecs.size());
        for(size_t i=0;i<d->glass.size();++i){
            const int y=38+int(i)*18;
            pageControl(2,L"STATIC",Tr(glassLabels[i]),0,220+int(i),8,y+2,190,13);
            auto value=std::to_wstring(d->before.glass[i]);
            d->glass[i]=pageControl(2,L"EDIT",value.c_str(),WS_TABSTOP|WS_BORDER|ES_NUMBER,120+int(i),212,y,66,15);
        }
        pageControl(2,L"STATIC",Tr(L"\u8272\u8c03 (#RRGGBB)"),0,228,8,166,190,13);
        d->tint=pageControl(2,L"EDIT",d->before.tint.c_str(),WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,128,212,164,66,15);
        pageControl(3,L"STATIC",Tr(L"\u53f0\u524d\u8c03\u5ea6\u6750\u8d28"),0,240,8,40,270,12);
        d->stageMaterial=pageControl(3,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,140,8,54,270,110);
        pageControl(18,L"STATIC",Tr(L"\u5168\u5c40\u6750\u8d28"),0,460,8,38,270,12);
        d->globalMaterial=pageControl(18,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,461,8,52,270,100);
        const wchar_t* materialLabels[]={L"\u5706\u7403",L"\u65b9\u821f",L"\u89e6\u63a7\u677f",L"Dial",L"\u624b\u67c4"};
        static_assert(std::size(materialLabels)==app::OverlayMaterialGroups.size());
        for(size_t i=0;i<d->overlayMaterials.size();++i){
            const int y=76+int(i)*28;
            pageControl(18,L"STATIC",Tr(materialLabels[i]),0,462+int(i)*2,8,y,270,12);
            d->overlayMaterials[i]=pageControl(18,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,463+int(i)*2,8,y+13,270,100);
        }
        const wchar_t* overlayLabels[]={
            L"\u5706\u7403\u5927\u5c0f (40-128)",L"\u5706\u7403\u4e0d\u900f\u660e\u5ea6 (%)",
            L"\u9ed8\u8ba4\u65b9\u821f\u5927\u5c0f (40-128)",L"\u9ed8\u8ba4\u65b9\u821f\u4e0d\u900f\u660e\u5ea6 (%)",
            L"\u89e6\u63a7\u677f\u5bbd\u5ea6 (180-900)",L"\u89e6\u63a7\u677f\u9ad8\u5ea6 (140-700)",L"\u89e6\u63a7\u677f\u4e0d\u900f\u660e\u5ea6 (%)",
            L"Dial \u5927\u5c0f (80-320)",L"Dial \u7075\u654f\u5ea6 (5-400%)",L"Dial \u4e0d\u900f\u660e\u5ea6 (%)",
                        L"\u624b\u67c4\u6ed1\u52a8\u8f93\u5165",L"\u624b\u67c4\u5feb\u901f\u8fde\u53d1",
            L"\u542f\u7528\u5168\u5c40\u624b\u52bf",L"\u677e\u624b\u540e\u89e6\u53d1\u957f\u6309",
            L"\u957f\u6309\u65f6\u95f4 (100-3000 ms)",L"\u624b\u6307\u6700\u5927\u95f4\u8ddd (40-3000)",L"\u5339\u914d\u4e25\u683c\u5ea6 (30-90)",
            L"\u542f\u7528\u9876\u90e8\u53ca\u5e95\u90e8\u624b\u52bf",L"\u6269\u5927\u8fb9\u7f18\u89e6\u53d1\u533a",L"\u900f\u660e\u8fb9\u7f18\u517c\u5bb9\u6a21\u5f0f",
            L"\u663e\u793a\u5e95\u90e8\u6307\u793a\u6761",L"\u9876\u90e8\u5de6\u4fa7\u5bbd\u5ea6 (5-50%)",L"\u9876\u90e8\u53f3\u4fa7\u5bbd\u5ea6 (5-50%)",
            L"\u4ec5\u5728\u5e73\u677f\u5f62\u6001\u8fd0\u884c\uff08\u5f85\u9a8c\u6536\uff09"
        };
        static_assert(std::size(overlayLabels)==app::NativeOverlaySpecs.size());
        for(size_t i=0;i<d->overlays.size();++i){
            const auto& spec=app::NativeOverlaySpecs[i];
            const int page=NativeSettingsDialog::OverlayPage(i),y=38+NativeSettingsDialog::OverlayRow(i)*18;
            const auto current=d->before.overlays[i];
            if(spec.boolean){
                d->overlays[i]=pageControl(page,L"BUTTON",Tr(overlayLabels[i]),WS_TABSTOP|BS_AUTOCHECKBOX,150+int(i),8,y,270,15);
                SendMessageW(d->overlays[i],BM_SETCHECK,current>0?BST_CHECKED:BST_UNCHECKED,0);
            }else{
                pageControl(page,L"STATIC",Tr(overlayLabels[i]),0,250+int(i),8,y+2,195,13);
                auto value=current<0?std::wstring(L"\u2014"):std::to_wstring(current);
                d->overlays[i]=pageControl(page,L"EDIT",value.c_str(),WS_TABSTOP|WS_BORDER|ES_NUMBER,150+int(i),212,y,66,15);
                SendMessageW(d->overlays[i],EM_SETLIMITTEXT,4,0);
            }
            if(!d->overlays[i]){EndDialog(hwnd,IDCANCEL);return TRUE;}
            if(current<0)EnableWindow(d->overlays[i],FALSE);
        }
        if(app::SupervisorReleaseApproved&&app::HasPackageIdentity())
            pageControl(0,L"BUTTON",Tr(L"\u7ba1\u7406\u5f00\u673a\u542f\u52a8"),WS_TABSTOP|BS_PUSHBUTTON,472,8,112,270,18);
        else
        pageControl(0,L"STATIC",Tr(L"\u81ea\u52a8\u542f\u505c\u9700\u5b8c\u6210\u8bbe\u5907\u5f62\u6001\u548c\u5b89\u5168\u9000\u51fa\u9a8c\u6536\u540e\u624d\u542f\u7528\u3002"),0,499,8,112,270,38);
        pageControl(7,L"STATIC",Tr(L"\u8fb9\u7f18\u603b\u5f00\u5173\u4e0d\u5f71\u54cd\u72ec\u7acb\u5de6\u53f3\u4fa7\u8fb9\u7ed1\u5b9a\u3002"),0,282,8,151,270,28);
        d->bindingScope=pageControl(8,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,314,8,35,270,140);
        d->profileEnabled=pageControl(8,L"BUTTON",Tr(L"\u542f\u7528\u5e94\u7528\u4e13\u5c5e\u624b\u52bf"),WS_TABSTOP|BS_AUTOCHECKBOX,315,8,55,270,15);
        pageControl(8,L"STATIC",Tr(L"\u624b\u52bf\u6216\u8fb9\u7f18\u533a\u57df"),0,283,8,75,270,12);
        d->bindingSlot=pageControl(8,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,310,8,87,270,140);
        pageControl(8,L"STATIC",Tr(L"\u52a8\u4f5c"),0,284,8,108,270,12);
        d->bindingAction=pageControl(8,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,311,8,120,270,140);
        d->bindingKeys=pageControl(8,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,312,8,141,270,15);
        d->bindingApply=pageControl(8,L"BUTTON",Tr(L"\u5e94\u7528\u7ed1\u5b9a"),WS_TABSTOP,313,8,160,100,17);
        d->bindingStatus=pageControl(8,L"STATIC",L"",0,285,112,159,166,26);
        if(!d->bindingScope||!d->profileEnabled||!d->bindingSlot||!d->bindingAction||!d->bindingKeys||!d->bindingApply||!d->bindingStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(SendMessageW(d->bindingScope,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(Tr(L"\u5168\u5c40\u7ed1\u5b9a")))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        for(const auto& profile:d->before.gestureProfiles){
            auto label=profile.name.empty()?profile.target:profile.name+L" - "+profile.target;
            if(SendMessageW(d->bindingScope,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
            d->profileEdits.push_back({profile.index,profile.target});
            d->removedProfileEdits.emplace_back();
        }
        SendMessageW(d->bindingScope,CB_SETCURSEL,0,0);
        const wchar_t* edges[]={L"\u5de6\u8fb9\u7f18",L"\u9876\u90e8\u53f3\u4fa7",L"\u5e95\u90e8\u8fb9\u7f18",L"\u53f3\u8fb9\u7f18",L"\u9876\u90e8\u5de6\u4fa7"};
        for(size_t i=0;i<app::BindingSlotCount;++i){
            auto slot=app::BindingSlotAt(i);
            std::wstring label;
            if(i>=app::IndicatorStart){
                label=Tr(L"\u5e95\u90e8\u6307\u793a\u6761");label+=L" - ";label+=input::IndicatorKeys[i-app::IndicatorStart];
            }else label=slot.edge>=0?Tr(edges[slot.edge]):std::to_wstring(slot.fingers)+L" - "+std::wstring(app::BindingGestures[slot.gesture]);

            if(SendMessageW(d->bindingSlot,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        SendMessageW(d->bindingSlot,CB_SETCURSEL,0,0);SendMessageW(d->bindingKeys,EM_SETLIMITTEXT,512,0);d->RefreshProfile();
        for(size_t i=0;i<d->regionOpacity.size();++i){
            int y=38+int(i)*20;
            std::wstring label=Tr(edges[i]);label+=L" (%)";
            if(i!=1&&i!=4){label+=L" - ";label+=Tr(L"\u65e7\u7248\u517c\u5bb9");}
            pageControl(9,L"STATIC",label.c_str(),0,290+int(i),8,y+2,195,14);
            auto value=d->before.regionOpacity[i];
            auto text=value<0?std::wstring(L"\u2014"):std::to_wstring(value);
            d->regionOpacity[i]=pageControl(9,L"EDIT",text.c_str(),WS_TABSTOP|WS_BORDER|ES_NUMBER,320+int(i),212,y,66,15);
            if(!d->regionOpacity[i]){EndDialog(hwnd,IDCANCEL);return TRUE;}
            SendMessageW(d->regionOpacity[i],EM_SETLIMITTEXT,3,0);
            if(value<0)EnableWindow(d->regionOpacity[i],FALSE);
        }
        pageControl(9,L"STATIC",Tr(L"\u900f\u660e\u8fb9\u7f18\u6a21\u5f0f\u4f7f\u7528\u4e94\u4e2a\u533a\u57df\u7684\u4e0d\u900f\u660e\u5ea6\u3002"),0,295,8,145,270,36);
        d->profilePick=pageControl(10,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,330,8,35,270,140);
        pageControl(10,L"STATIC",Tr(L"\u540d\u79f0"),0,340,8,57,50,12);
        d->profileName=pageControl(10,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,331,60,54,218,15);
        pageControl(10,L"STATIC",Tr(L"\u5e94\u7528\u76ee\u6807"),0,341,8,76,50,12);
        d->profileTarget=pageControl(10,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,332,60,73,153,15);
        auto browse=pageControl(10,L"BUTTON",Tr(L"\u6d4f\u89c8\u2026"),WS_TABSTOP,333,215,73,63,15);
        const wchar_t* labels[]={L"\u677e\u624b\u540e\u89e6\u53d1\u957f\u6309",L"\u957f\u6309\u65f6\u95f4 (100-3000 ms)",L"\u624b\u6307\u6700\u5927\u95f4\u8ddd (40-3000)",L"\u5339\u914d\u4e25\u683c\u5ea6 (30-90)"};
        for(size_t i=0;i<d->profileOptions.size();++i){
            int y=92+int(i)*16;
            if(i==0)d->profileOptions[i]=pageControl(10,L"BUTTON",Tr(labels[i]),WS_TABSTOP|BS_AUTOCHECKBOX,350+int(i),8,y,270,15);
            else{
                pageControl(10,L"STATIC",Tr(labels[i]),0,345+int(i),8,y+2,195,12);
                d->profileOptions[i]=pageControl(10,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_NUMBER,350+int(i),212,y,66,15);
                SendMessageW(d->profileOptions[i],EM_SETLIMITTEXT,4,0);
            }
            if(!d->profileOptions[i]){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        d->profileStage=pageControl(10,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,334,8,158,88,17);
        d->profileRemove=pageControl(10,L"BUTTON",Tr(L"\u5220\u9664"),WS_TABSTOP,335,99,158,88,17);
        d->profileAdd=pageControl(10,L"BUTTON",Tr(L"\u6dfb\u52a0"),WS_TABSTOP,336,190,158,88,17);
        d->profileStatus=pageControl(10,L"STATIC",L"",0,342,8,178,270,26);
        if(!d->profilePick||!d->profileName||!d->profileTarget||!browse||!d->profileStage||!d->profileRemove||!d->profileAdd||!d->profileStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->profileName,EM_SETLIMITTEXT,256,0);SendMessageW(d->profileTarget,EM_SETLIMITTEXT,32767,0);
        if(SendMessageW(d->profilePick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(Tr(L"\u65b0\u589e\u914d\u7f6e")))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        for(const auto& profile:d->before.gestureProfiles){
            auto label=profile.name.empty()?profile.target:profile.name+L" - "+profile.target;
            if(SendMessageW(d->profilePick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        SendMessageW(d->profilePick,CB_SETCURSEL,0,0);d->RefreshProfileManager();
        d->overlayPick=pageControl(11,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,360,8,35,270,140);
        d->overlayField=pageControl(11,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,361,8,60,270,140);
        d->overlayAction=pageControl(11,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,362,8,86,270,140);
        d->overlayValue=pageControl(11,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,363,8,111,270,17);
        d->overlayApply=pageControl(11,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,364,8,136,270,19);
        d->overlayStatus=pageControl(11,L"STATIC",L"",0,365,8,162,270,38);
        if(!d->overlayPick||!d->overlayField||!d->overlayAction||!d->overlayValue||!d->overlayApply||!d->overlayStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->overlayValue,EM_SETLIMITTEXT,512,0);
        for(const auto& p:d->before.overlayProfiles){
            auto label=std::wstring(app::OverlayProfileLists[size_t(p.kind)])+L" - "+(p.name.empty()?p.target:p.name+L" - "+p.target);
            if(SendMessageW(d->overlayPick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
            d->overlayProfileEdits.push_back({p.kind,p.index,p.target});
            d->removedOverlayEdits.emplace_back();
        }
        SendMessageW(d->overlayPick,CB_SETCURSEL,0,0);d->RefreshOverlayProfile();
        d->overlayManage=pageControl(12,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,370,8,35,270,140);
        pageControl(12,L"STATIC",Tr(L"\u540d\u79f0"),0,380,8,59,50,12);
        d->overlayName=pageControl(12,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,371,60,56,218,15);
        pageControl(12,L"STATIC",Tr(L"\u5e94\u7528\u76ee\u6807"),0,381,8,81,50,12);
        d->overlayTarget=pageControl(12,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,372,60,78,153,15);
        d->overlayBrowse=pageControl(12,L"BUTTON",Tr(L"\u6d4f\u89c8\u2026"),WS_TABSTOP,373,215,78,63,15);
        d->overlaySaveName=pageControl(12,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,374,8,105,88,18);
        d->overlayRemove=pageControl(12,L"BUTTON",Tr(L"\u5220\u9664"),WS_TABSTOP,375,99,105,88,18);
        d->overlayAdd=pageControl(12,L"BUTTON",Tr(L"\u6dfb\u52a0"),WS_TABSTOP,376,190,105,88,18);
        d->overlayManageStatus=pageControl(12,L"STATIC",L"",0,382,8,131,270,54);
        if(!d->overlayManage||!d->overlayName||!d->overlayTarget||!d->overlayBrowse||!d->overlaySaveName||!d->overlayRemove||!d->overlayAdd||!d->overlayManageStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->overlayName,EM_SETLIMITTEXT,256,0);SendMessageW(d->overlayTarget,EM_SETLIMITTEXT,32767,0);
        for(auto module:app::OverlayProfileLists){
            auto label=std::wstring(Tr(L"\u65b0\u589e\u914d\u7f6e"))+L" - "+module;
            if(SendMessageW(d->overlayManage,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        for(const auto& p:d->before.overlayProfiles){
            auto label=std::wstring(app::OverlayProfileLists[size_t(p.kind)])+L" - "+(p.name.empty()?p.target:p.name+L" - "+p.target);
            if(SendMessageW(d->overlayManage,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        SendMessageW(d->overlayManage,CB_SETCURSEL,0,0);d->RefreshOverlayManager();
        d->itemGroup=pageControl(13,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,390,8,35,270,140);
        d->itemPick=pageControl(13,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,391,8,60,270,140);
        d->itemField=pageControl(13,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,392,8,85,270,140);
        d->itemAction=pageControl(13,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,393,8,110,270,140);
        d->itemText=pageControl(13,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,394,8,135,270,16);
        d->itemApply=pageControl(13,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,395,8,157,270,18);
        d->itemPreset=pageControl(13,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,397,8,180,80,100);
        d->itemAdd=pageControl(13,L"BUTTON",Tr(L"\u6dfb\u52a0"),WS_TABSTOP,398,90,180,45,17);
        d->itemRemove=pageControl(13,L"BUTTON",Tr(L"\u5220\u9664"),WS_TABSTOP,399,137,180,45,17);
        d->itemUp=pageControl(13,L"BUTTON",L"\u2191",WS_TABSTOP,400,184,180,22,17);
        d->itemDown=pageControl(13,L"BUTTON",L"\u2193",WS_TABSTOP,401,208,180,22,17);
        d->itemReset=pageControl(13,L"BUTTON",Tr(L"\u91cd\u7f6e"),WS_TABSTOP,402,232,180,46,17);
        d->itemStatus=pageControl(13,L"STATIC",L"",0,396,8,201,270,22);
        if(!d->itemGroup||!d->itemPick||!d->itemField||!d->itemAction||!d->itemText||!d->itemApply||!d->itemStatus||!d->itemPreset||!d->itemAdd||!d->itemRemove||!d->itemUp||!d->itemDown||!d->itemReset){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->itemText,EM_SETLIMITTEXT,512,0);
        for(auto preset:app::DialPresets)if(SendMessageW(d->itemPreset,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(preset))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->itemPreset,CB_SETCURSEL,0,0);
        for(const auto& group:d->before.overlayItems){
            if(SendMessageW(d->itemGroup,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(group.name.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
            app::OverlayItemListEdit list{group.scope,uint32_t(group.items.size())};
            for(uint32_t i=0;i<list.originalCount;++i)list.order.push_back(i);
            d->itemLists.push_back(std::move(list));
        }
        SendMessageW(d->itemGroup,CB_SETCURSEL,0,0);d->RefreshItemGroup();
        d->tabletSlot=pageControl(14,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,410,8,35,270,150);
        d->tabletAction=pageControl(14,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,411,8,62,270,140);
        d->tabletKeys=pageControl(14,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,412,8,90,270,17);
        d->tabletApply=pageControl(14,L"BUTTON",Tr(L"\u5e94\u7528\u7ed1\u5b9a"),WS_TABSTOP,413,8,116,270,18);
        d->tabletStatus=pageControl(14,L"STATIC",L"",0,414,8,142,270,30);
        pageControl(14,L"STATIC",Tr(L"\u6b64\u5904\u4ec5\u7f16\u8f91\u52a8\u4f5c\u3002\u8bbe\u5907\u9009\u62e9\u3001\u9a8c\u8bc1\u4e0e\u6388\u6743\u4ecd\u4f7f\u7528\u6258\u76d8\u83dc\u5355\u3002"),0,415,8,177,270,40);
        if(!d->tabletSlot||!d->tabletAction||!d->tabletKeys||!d->tabletApply||!d->tabletStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        const wchar_t* buttons[]={L"\u7535\u6e90\u952e",L"\u97f3\u91cf+",L"\u97f3\u91cf-"};
        const wchar_t* patterns[]={L"\u5355\u51fb",L"\u53cc\u51fb",L"\u4e09\u51fb",L"\u957f\u6309"};
        for(size_t i=0;i<app::TabletBindingCount;++i){
            std::wstring label;
            if(i<12)label=std::wstring(Tr(buttons[i/4]))+L" - "+Tr(patterns[i%4]);
            else label=std::wstring(Tr(buttons[i==14?1:0]))+L" + "+Tr(buttons[i==12?1:2]);
            if(SendMessageW(d->tabletSlot,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        }
        SendMessageW(d->tabletSlot,CB_SETCURSEL,0,0);SendMessageW(d->tabletKeys,EM_SETLIMITTEXT,512,0);d->RefreshTabletBinding();
        d->physicalPick=pageControl(15,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,420,8,35,270,140);
        d->physicalField=pageControl(15,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,421,8,60,270,140);
        d->physicalAction=pageControl(15,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,422,8,85,270,140);
        d->physicalText=pageControl(15,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,423,8,111,270,17);
        d->physicalApply=pageControl(15,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,424,8,136,270,19);
        d->physicalStatus=pageControl(15,L"STATIC",L"",0,425,8,162,270,35);
        d->physicalSource=pageControl(15,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST,426,8,200,84,100);
        d->physicalAdd=pageControl(15,L"BUTTON",Tr(L"\u6dfb\u52a0"),WS_TABSTOP,427,94,200,43,17);
        d->physicalRemove=pageControl(15,L"BUTTON",Tr(L"\u5220\u9664"),WS_TABSTOP,428,139,200,43,17);
        d->physicalUp=pageControl(15,L"BUTTON",L"\u2191",WS_TABSTOP,429,184,200,22,17);
        d->physicalDown=pageControl(15,L"BUTTON",L"\u2193",WS_TABSTOP,430,208,200,22,17);
        d->physicalReset=pageControl(15,L"BUTTON",Tr(L"\u91cd\u7f6e"),WS_TABSTOP,431,232,200,46,17);
        if(!d->physicalSource||!d->physicalAdd||!d->physicalRemove||!d->physicalUp||!d->physicalDown||!d->physicalReset){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(!d->physicalPick||!d->physicalField||!d->physicalAction||!d->physicalText||!d->physicalApply||!d->physicalStatus){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->physicalText,EM_SETLIMITTEXT,512,0);
        const wchar_t* sources[]={L"Keyboard",L"Xbox",L"Pen"};
        for(auto source:sources)if(SendMessageW(d->physicalSource,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(source))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->physicalSource,CB_SETCURSEL,0,0);
        for(const auto& f:d->before.physicalBindings)d->physicalPending.push_back({f.index,f.source});
        if(d->before.physicalOrder)d->physicalList.order=*d->before.physicalOrder;
        d->RefreshPhysicalList();
        d->shapePick=pageControl(16,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,440,8,35,270,140);
        d->shapeName=pageControl(16,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,441,8,56,203,15);
        d->shapeFingers=pageControl(16,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_NUMBER,442,215,56,63,15);
        d->shapeCanvas=pageControl(16,L"STATIC",L"",WS_BORDER|SS_NOTIFY,443,8,75,270,78);
        d->shapeAction=pageControl(16,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,444,8,157,270,140);
        d->shapeKeys=pageControl(16,L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,445,8,178,270,15);
        d->shapeApply=pageControl(16,L"BUTTON",Tr(L"\u5e94\u7528\u914d\u7f6e"),WS_TABSTOP,446,8,196,70,18);
        d->shapeRemove=pageControl(16,L"BUTTON",Tr(L"\u5220\u9664"),WS_TABSTOP,447,80,196,60,18);
        d->shapeStatus=pageControl(16,L"STATIC",L"",0,448,143,194,135,29);
        if(!d->shapePick||!d->shapeName||!d->shapeFingers||!d->shapeCanvas||!d->shapeAction||!d->shapeKeys||!d->shapeApply||!d->shapeRemove||!d->shapeStatus||!SetWindowSubclass(d->shapeCanvas,NativeSettingsDialog::ShapeCanvasProc,1,reinterpret_cast<DWORD_PTR>(d))){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->shapeName,EM_SETLIMITTEXT,128,0);SendMessageW(d->shapeFingers,EM_SETLIMITTEXT,1,0);SendMessageW(d->shapeKeys,EM_SETLIMITTEXT,512,0);
        for(const auto& f:d->before.customGestures){
            if(SendMessageW(d->shapePick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(f.label.c_str()))<0){EndDialog(hwnd,IDCANCEL);return TRUE;}
            d->shapePending.emplace_back();
        }
        SendMessageW(d->shapePick,CB_SETCURSEL,0,0);d->RefreshShape();
        pageControl(17,L"STATIC",Tr(L"\u6b64\u9875\u4ec5\u64cd\u4f5c\u5df2\u4fdd\u5b58\u7684\u914d\u7f6e\u3002\u672a\u4fdd\u5b58\u7684\u4fee\u6539\u5c06\u88ab\u4e22\u5f03\u3002"),0,450,8,35,270,32);
        auto exportButton=pageControl(17,L"BUTTON",Tr(L"\u5bfc\u51fa\u914d\u7f6e"),WS_TABSTOP,451,8,72,270,22);
        auto importButton=pageControl(17,L"BUTTON",Tr(L"\u5bfc\u5165\u914d\u7f6e"),WS_TABSTOP,452,8,101,270,22);
        auto resetButton=pageControl(17,L"BUTTON",Tr(L"\u6062\u590d\u9ed8\u8ba4\u8bbe\u7f6e"),WS_TABSTOP,453,8,130,270,22);
        auto keepButton=pageControl(17,L"BUTTON",Tr(L"\u6062\u590d\u9ed8\u8ba4\uff08\u4fdd\u7559\u5feb\u6377\u5e94\u7528\uff09"),WS_TABSTOP,454,8,159,270,22);
        pageControl(17,L"STATIC",Tr(L"\u5bfc\u5165\u548c\u91cd\u7f6e\u524d\u4f1a\u81ea\u52a8\u5907\u4efd\uff0c\u9700\u8981\u624b\u52a8\u6062\u590d\u8f93\u5165\u670d\u52a1\u3002"),0,455,8,189,270,30);
        if(!exportButton||!importButton||!resetButton||!keepButton){EndDialog(hwnd,IDCANCEL);return TRUE;}
        d->error=control(L"STATIC",L"",0,204,8,225,270,26);
        HWND advanced=control(L"BUTTON",Tr(L"\u9ad8\u7ea7\u8bbe\u7f6e\u2026"),WS_TABSTOP,107,8,254,128,17);
        HWND save=control(L"BUTTON",Tr(L"\u4fdd\u5b58"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,142,254,66,17);
        HWND cancel=control(L"BUTTON",Tr(L"\u53d6\u6d88"),WS_TABSTOP,IDCANCEL,212,254,66,17);
        if(!d->navigation||!d->stageMaterial||!d->language||!d->scale||!d->material||!d->radius||!d->tint||!d->error||!advanced||!save||!cancel||
           !d->globalMaterial||std::any_of(d->overlayMaterials.begin(),d->overlayMaterials.end(),[](HWND h){return !h;})||
           std::any_of(d->glass.begin(),d->glass.end(),[](HWND h){return !h;})){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->radius,EM_SETLIMITTEXT,3,0);SendMessageW(d->tint,EM_SETLIMITTEXT,7,0);
        for(auto field:d->glass)SendMessageW(field,EM_SETLIMITTEXT,3,0);
        if(!d->allowAdvanced){ShowWindow(advanced,SW_HIDE);EnableWindow(advanced,FALSE);}
        d->SelectPage(0);
        const wchar_t* languages[]={Tr(L"\u8ddf\u968f\u7cfb\u7edf"),L"\u7b80\u4f53\u4e2d\u6587",L"\u7e41\u9ad4\u4e2d\u6587",L"English",L"\u65e5\u672c\u8a9e",L"\ud55c\uad6d\uc5b4",L"Deutsch",L"Fran\u00e7ais",L"Espa\u00f1ol"};
        const wchar_t* materials[]={Tr(L"\u7ee7\u627f\u73b0\u6709\u6750\u8d28"),Tr(L"\u4e9a\u514b\u529b"),Tr(L"\u4e91\u6bcd"),Tr(L"\u7eaf\u8272"),Tr(L"\u6db2\u6001\u73bb\u7483"),Tr(L"\u78e8\u7802\u73bb\u7483"),Tr(L"\u81ea\u5b9a\u4e49\u73bb\u7483")};
        auto fill=[&](HWND combo,const wchar_t* const* choices,size_t count,int current){
            for(size_t i=0;i<count;++i)if(SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(choices[i]))<0)return false;
            if(current<0){if(SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(Tr(L"\u4fdd\u7559\u5f53\u524d\u503c")))<0)return false;current=int(count);}
            return SendMessageW(combo,CB_SETCURSEL,current,0)!=CB_ERR;
        };
        if(!fill(d->language,languages,std::size(languages),d->before.language)||!fill(d->material,materials,std::size(materials),d->before.material)||!fill(d->stageMaterial,materials,std::size(materials),d->before.stageMaterial)){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(!fill(d->globalMaterial,materials+1,std::size(materials)-1,d->before.globalMaterial>0?d->before.globalMaterial-1:-1)){EndDialog(hwnd,IDCANCEL);return TRUE;}
        for(size_t i=0;i<d->overlayMaterials.size();++i)if(!fill(d->overlayMaterials[i],materials,std::size(materials),d->before.overlayMaterials[i])){EndDialog(hwnd,IDCANCEL);return TRUE;}
        SendMessageW(d->scale,EM_SETLIMITTEXT,3,0);
        if(!SetTimer(hwnd,1,200,nullptr)){EndDialog(hwnd,IDCANCEL);return TRUE;}
        return TRUE;
    }
    if(!d)return FALSE;
    if(msg==WM_COMMAND){
        switch(LOWORD(wp)){
        case 301:if(HIWORD(wp)==CBN_SELCHANGE)d->SelectPage(int(SendMessageW(d->navigation,CB_GETCURSEL,0,0)));return TRUE;
        case 310:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshBinding();return TRUE;
        case 311:if(HIWORD(wp)==CBN_SELCHANGE){auto i=SendMessageW(d->bindingAction,CB_GETCURSEL,0,0);EnableWindow(d->bindingKeys,i>=0&&SendMessageW(d->bindingAction,CB_GETITEMDATA,i,0)==1);}return TRUE;
        case 313:d->StageBinding();return TRUE;
        case 314:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshProfile();return TRUE;
        case 315:if(HIWORD(wp)==BN_CLICKED)d->StageProfileEnabled();return TRUE;
        case 330:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshProfileManager();return TRUE;
        case 333:if(SendMessageW(d->profilePick,CB_GETCURSEL,0,0)==0&&input::DesktopGate{}.CanInteract()){
            auto file=PickLauncherFile(hwnd);
            if(file&&app::GestureProfileNewTarget(file->target)&&input::DesktopGate{}.CanInteract()&&IsWindow(hwnd)){
                SetWindowTextW(d->profileName,file->name.c_str());SetWindowTextW(d->profileTarget,file->target.c_str());
            }
        }return TRUE;
        case 334:d->StageProfile();return TRUE;
        case 335:d->ToggleRemoveProfile(hwnd);return TRUE;
        case 336:d->StageAddProfile();return TRUE;
        case 360:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshOverlayProfile();return TRUE;
        case 361:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshOverlayField();return TRUE;
        case 362:if(HIWORD(wp)==CBN_SELCHANGE){auto i=SendMessageW(d->overlayAction,CB_GETCURSEL,0,0);EnableWindow(d->overlayValue,i>=0&&SendMessageW(d->overlayAction,CB_GETITEMDATA,i,0)==1);}return TRUE;
        case 364:d->StageOverlayProfile();return TRUE;
        case 370:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshOverlayManager();return TRUE;
        case 373:if(d->OverlayManageSelection()>=0&&d->OverlayManageSelection()<3&&input::DesktopGate{}.CanInteract()){
            auto file=PickLauncherFile(hwnd);
            if(file&&app::GestureProfileNewTarget(file->target)&&input::DesktopGate{}.CanInteract()&&IsWindow(hwnd)){
                SetWindowTextW(d->overlayName,file->name.c_str());SetWindowTextW(d->overlayTarget,file->target.c_str());
            }
        }return TRUE;
        case 374:d->RenameOverlay();return TRUE;
        case 375:d->RemoveOverlay(hwnd);return TRUE;
        case 376:d->AddOverlay();return TRUE;
        case 390:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshItemGroup();return TRUE;
        case 391:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshItemPick();return TRUE;
        case 392:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshItemField();return TRUE;
        case 393:if(HIWORD(wp)==CBN_SELCHANGE){
            auto g=d->ItemGroupIndex(),i=d->ItemIndex(g);auto field=SendMessageW(d->itemField,CB_GETCURSEL,0,0),n=SendMessageW(d->itemAction,CB_GETCURSEL,0,0);
            if(g>=0&&i>=0){
                const auto& group=d->before.overlayItems[g];const auto& item=group.items[i];
                bool binding=group.scope.kind==app::OverlayProfileKind::Ark?field==2:(field==1||(field>=2&&item.preset==0));
                EnableWindow(d->itemText,binding&&n>=0&&SendMessageW(d->itemAction,CB_GETITEMDATA,n,0)==1);
            }
        }return TRUE;
        case 395:d->StageItem();return TRUE;
        case 398:case 399:case 400:case 401:case 402:d->StageItemList(hwnd,int(LOWORD(wp))-398);return TRUE;
        case 410:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshTabletBinding();return TRUE;
        case 411:if(HIWORD(wp)==CBN_SELCHANGE){auto n=SendMessageW(d->tabletAction,CB_GETCURSEL,0,0);EnableWindow(d->tabletKeys,n>=0&&SendMessageW(d->tabletAction,CB_GETITEMDATA,n,0)==1);}return TRUE;
        case 413:d->StageTabletBinding();return TRUE;
        case 420:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshPhysical();return TRUE;
        case 421:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshPhysicalField();return TRUE;
        case 422:if(HIWORD(wp)==CBN_SELCHANGE&&d->PhysicalField()==1){
            auto n=SendMessageW(d->physicalAction,CB_GETCURSEL,0,0);
            EnableWindow(d->physicalText,n>=0&&SendMessageW(d->physicalAction,CB_GETITEMDATA,n,0)==1);
        }return TRUE;
        case 424:d->StagePhysical();return TRUE;
        case 440:if(HIWORD(wp)==CBN_SELCHANGE)d->RefreshShape();return TRUE;
        case 444:if(HIWORD(wp)==CBN_SELCHANGE){auto n=SendMessageW(d->shapeAction,CB_GETCURSEL,0,0);EnableWindow(d->shapeKeys,n>=0&&SendMessageW(d->shapeAction,CB_GETITEMDATA,n,0)==1);}return TRUE;
        case 446:d->StageShape();return TRUE;
        case 447:d->RemoveShape(hwnd);return TRUE;
        case 427:case 428:case 429:case 430:case 431:d->StagePhysicalList(hwnd,int(LOWORD(wp))-427);return TRUE;
        case 451:case 452:case 453:case 454:
            if(input::DesktopGate{}.CanInteract()&&app::LifecycleMessageBox(hwnd,app::Tr(L"\u6b64\u64cd\u4f5c\u5c06\u5173\u95ed\u8bbe\u7f6e\u7a97\u53e3\u5e76\u4e22\u5f03\u672a\u4fdd\u5b58\u7684\u4fee\u6539\u3002\u7ee7\u7eed\uff1f"),L"TouchToys",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES&&input::DesktopGate{}.CanInteract())EndDialog(hwnd,LOWORD(wp));
            return TRUE;
        case IDOK:if(d->Save())EndDialog(hwnd,IDOK);return TRUE;
        case 472:
            if(app::SupervisorReleaseApproved&&input::DesktopGate{}.CanInteract()&&!app::ModalCancellationSession::Cancelled())
                app::OpenStartupSettings();
            return TRUE;
        case 107:if(d->allowAdvanced&&input::DesktopGate{}.CanInteract())EndDialog(hwnd,107);return TRUE;
        case IDCANCEL:EndDialog(hwnd,IDCANCEL);return TRUE;
        }
    }
    if(msg==WM_TIMER){if(!input::DesktopGate{}.CanInteract()){d->CancelShapeCapture();EndDialog(hwnd,IDCANCEL);}return TRUE;}
    if(msg==WM_CLOSE){d->CancelShapeCapture();EndDialog(hwnd,IDCANCEL);return TRUE;}
    if(msg==WM_DESTROY){KillTimer(hwnd,1);return TRUE;}
    return FALSE;
}
inline NativeSettingsResult ShowNativeSettings(HWND owner,const app::NativeSettingsFields& fields,app::NativeSettingsEdit& edit,bool allowAdvanced=true){
    if(app::ModalCancellationSession::Cancelled())return NativeSettingsResult::Cancel;
    NativeSettingsDialog state{};state.before=fields;state.allowAdvanced=allowAdvanced;
    struct alignas(DWORD) Template{DLGTEMPLATE dialog;WORD menu{},windowClass{},title{};} form{};
    form.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    form.dialog.cx=286;form.dialog.cy=280;
    auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,NativeSettingsProc,reinterpret_cast<LPARAM>(&state));
    app::ModalCancellationSession::NotifyUnwind();
    if(app::ModalCancellationSession::Cancelled())return NativeSettingsResult::Cancel;
    if(result==IDOK){edit=state.edit;return NativeSettingsResult::Save;}
    switch(result){
    case 107:return NativeSettingsResult::Advanced;
    case 451:return NativeSettingsResult::Export;
    case 452:return NativeSettingsResult::Import;
    case 453:return NativeSettingsResult::Reset;
    case 454:return NativeSettingsResult::ResetKeepLaunchers;
    default:return NativeSettingsResult::Cancel;
    }
}
}