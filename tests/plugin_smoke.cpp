// Offline host smoke: place this in an isolated staging directory next to
// ts3localaudio.dll + its matching resource folder. Never point at a TS profile.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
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
    auto freePlugin=get<void(*)(void*)>(dll,"ts3plugin_freeMemory");
    TS3Functions api{};api.getConfigPath=profile;api.logMessage=logLine;
    setApi(api);
    for(int run=0;run<2;++run){
        check(init()==0,"init");
        PluginMenuItem** list=nullptr;char* icon=nullptr;menus(&list,&icon);
        check(list,"menu list");
        int n=0;while(list[n]&&n<64){check(list[n]->text[0],"menu text");freePlugin(list[n++]);}
        check(n>=4&&n<64,"menu count");freePlugin(list);if(icon)freePlugin(icon);
        for(int channels:{1,2})for(int frames:{1,127,480,960,2048,4096}){
            std::vector<short> data(frames*channels+2);
            for(size_t i=0;i<data.size();i++)data[i]=static_cast<short>(i*137u);
            auto expected=data;int edited=4;
            edit(1,data.data()+1,frames,channels,&edited);
            check(data==expected&&edited==4,"idle callback changed samples or flags");
        }
        shutdown();
        std::printf("PASS round=%d menus=%d init, idle voice, shutdown\n",run+1,n);
    }
    FreeLibrary(dll);
}
