// Offline host smoke: place this in an isolated staging directory next to
// ts3localaudio.dll + its matching resource folder. Never point at a TS profile.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <cstdint>
#include "teamspeak/public_definitions.h"
#include "teamlog/logtypes.h"
#include "ts3_functions.h"

static void check(bool ok,const char* what){
    if(!ok){std::fprintf(stderr,"FAIL %s (Win32=%lu)\n",what,GetLastError());std::exit(1);}
}
static void profile(char* out,size_t cap){std::snprintf(out,cap,".\\smoke-profile");}
static unsigned int logLine(const char* msg,LogLevel,const char*,uint64){
    std::printf("host log: %s\n",msg);return 0;
}
static std::vector<std::string> reports(){
    const auto dir=std::filesystem::path("smoke-profile")/"LocalAudio-Logs";std::vector<std::string> v;
    if(std::filesystem::exists(dir))for(const auto& e:std::filesystem::directory_iterator(dir)){
        if(e.path().extension()!=".log")continue;
        std::ifstream f(e.path(),std::ios::binary);
        v.emplace_back(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());
    }return v;
}
template<class Fn> Fn get(HMODULE dll,const char* name){
    auto p=GetProcAddress(dll,name);check(p!=nullptr,name);return reinterpret_cast<Fn>(p);
}
int main(){
    check(CreateDirectoryA("smoke-profile",nullptr)||GetLastError()==ERROR_ALREADY_EXISTS,"profile dir");
    check(GetFileAttributesA("smoke-profile\\ts3-localaudio.ini")==INVALID_FILE_ATTRIBUTES,"fresh profile");
    auto dll=LoadLibraryW(L".\\ts3localaudio.dll");
    check(dll!=nullptr,"DLL load");
    auto name=get<const char*(*)()>(dll,"ts3plugin_name");
    auto version=get<const char*(*)()>(dll,"ts3plugin_version");
    check(get<int(*)()>(dll,"ts3plugin_apiVersion")()==26,"TS3 API 26");
    std::printf("loaded %s version=%s API=26\n",name(),version());
    auto setApi=get<void(*)(TS3Functions)>(dll,"ts3plugin_setFunctionPointers");
    auto init=get<int(*)()>(dll,"ts3plugin_init");
    auto shutdown=get<void(*)()>(dll,"ts3plugin_shutdown");
    auto edit=get<void(*)(uint64,short*,int,int,int*)>(dll,"ts3plugin_onEditCapturedVoiceDataEvent");
    auto menus=get<void(*)(PluginMenuItem***,char**)>(dll,"ts3plugin_initMenus");
    auto menuClick=get<void(*)(uint64,PluginMenuType,int,uint64)>(dll,"ts3plugin_onMenuItemEvent");
    auto freePlugin=get<void(*)(void*)>(dll,"ts3plugin_freeMemory");
    TS3Functions api{};api.getConfigPath=profile;api.logMessage=logLine;
    setApi(api);
    for(int run=0;run<2;++run){
        check(init()==0,"init");
        PluginMenuItem** list=nullptr;char* icon=nullptr;menus(&list,&icon);
        check(list,"menu list");
        int n=0;unsigned logMenus=0;
        while(n<64&&list[n]){check(list[n]->text[0],"menu text");
            if(list[n]->id>=6&&list[n]->id<=8&&list[n]->type==PLUGIN_MENU_TYPE_GLOBAL)logMenus|=1u<<(list[n]->id-6);
            freePlugin(list[n++]);}
        check(logMenus==7,"diagnostic menus start/stop/folder");
        check(reports().size()==static_cast<size_t>(run),"no automatic resume/log on init");
        menuClick(0,PLUGIN_MENU_TYPE_CHANNEL,6,0);
        check(reports().size()==static_cast<size_t>(run),"channel menu does not start global action");
        menuClick(0,PLUGIN_MENU_TYPE_GLOBAL,6,0);menuClick(0,PLUGIN_MENU_TYPE_GLOBAL,6,0);
        check(reports().size()==static_cast<size_t>(run+1),"one report after duplicate start");
        check(n>=4&&n<64,"menu count");freePlugin(list);if(icon)freePlugin(icon);
        for(int channels:{1,2})for(int frames:{1,127,480,960,2048,4096}){
            std::vector<short> data(frames*channels+2);
            for(size_t i=0;i<data.size();i++)data[i]=static_cast<short>(i*137u);
            auto expected=data;int edited=4;
            edit(1,data.data()+1,frames,channels,&edited);
            check(data==expected&&edited==4,"idle callback changed samples or flags");
        }
        if(!run)menuClick(0,PLUGIN_MENU_TYPE_GLOBAL,7,0);
        shutdown();
        bool closed=false,activity=false;
        for(const auto& log:reports()){
            const char* end=run?"END reason=client_shutdown":"END reason=manual";
            if(log.find(end)==std::string::npos)continue;
            closed=true;activity|=log.find("mic_in=")!=std::string::npos && log.find("out=")!=std::string::npos;
            check(log.find("smoke-profile")==std::string::npos,"report has no profile name/path");
        }
        check(closed&&activity,"actual menu/callback and manual/shutdown footer");
        std::printf("PASS round=%d menus=%d init, idle voice, shutdown\n",run+1,n);
    }
    FreeLibrary(dll);
}
