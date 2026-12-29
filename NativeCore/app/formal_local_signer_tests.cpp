#include "supervisor_trust.h"
#include <iostream>
#include <string>
using namespace touchtoys::app;
int main(){
    const auto expected=std::string(64,'A');
    const auto parsed=ParseFormalLocalSignerPin(expected);
    if(!parsed||(*parsed)[0]!=0xAA||(*parsed)[31]!=0xAA)return 1;
    if(ParseFormalLocalSignerPin(""))return 2;
    if(ParseFormalLocalSignerPin(std::string(63,'A')))return 3;
    if(ParseFormalLocalSignerPin(expected+"\n"))return 4;
    if(ParseFormalLocalSignerPin(std::string(64,'a')))return 5;
    if(ParseFormalLocalSignerPin(std::string(64,'G')))return 6;
    auto hasNul=expected;hasNul[33]='\0';
    if(ParseFormalLocalSignerPin(hasNul))return 7;
    if(LoadSupervisorSignerPin()||OriginalHostRuntimeEnabled())return 8;
    if(touchtoys::input::TabletSignerAllowed(false,parsed,parsed))return 9;
    auto other=expected;other[12]='B';
    if(touchtoys::input::TabletSignerAllowed(true,parsed,ParseFormalLocalSignerPin(other)))return 10;
    if(!touchtoys::input::TabletSignerAllowed(true,parsed,parsed))return 11;
    if(!SupervisorRoleTokenAllowed(SupervisorRole::Host,0,false)||!SupervisorRoleTokenAllowed(SupervisorRole::Core,0,false)||SupervisorRoleTokenAllowed(SupervisorRole::Host,1,false)||SupervisorRoleTokenAllowed(SupervisorRole::Core,1,false)||SupervisorRoleTokenAllowed(SupervisorRole::Host,0,true)||SupervisorRoleTokenAllowed(SupervisorRole::Core,0,true))return 12;
    std::cout<<"Formal local signer policy passed (unpackaged process denied)\n";
    return 0;
}
