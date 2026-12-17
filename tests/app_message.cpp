#include "../shared/app_message.h"
#include <cassert>
#include <cstdio>
#include <vector>

struct App { std::string exe,display; int pid; bool playing; };
int main(){
    const auto utf8=[](const std::string& value){return value;};
    std::vector<App> apps;
    const auto icon=[](int){return "data:image/png;base64,"+std::string(9000,'A');};
    for(int i=0;i<80;++i)apps.push_back({"app"+std::to_string(i)+".exe","播放器 \"A\"\\B\n",i+1,i==0});
    auto old=nlohmann::json::array();
    for(const auto& app:apps)old.push_back({{"exe",app.exe},{"display",app.display},{"pid",app.pid},{"playing",app.playing},{"icon",icon(app.pid)}});
    const auto before=nlohmann::json({{"type","apps"},{"apps",old}}).dump().size();
    assert(before>la::kWebMessageBytes);
    auto msg=la::AppListMessage(apps,utf8,icon);
    assert(!msg["partial"].get<bool>()&&msg["type"]=="apps");
    assert(msg.dump().size()<=la::kWebMessageBytes&&msg["apps"].size()==apps.size());
    assert(msg["apps"][0]["icon"]==icon(1));
    assert(msg["apps"].back()["icon"]=="");
    for(size_t i=0;i<apps.size();++i){
        assert(msg["apps"][i]["exe"]==apps[i].exe);
        assert(msg["apps"][i]["display"]==apps[i].display);
    }
    std::printf("PASS 80 app rows; old=%zu B bounded=%zu B\n",before,msg.dump().size());
    apps.assign(1200,{"player.exe",std::string(500,'\t'),1,false});
    msg=la::AppListMessage(apps,utf8,[](int){return std::string(250000,'"');});
    assert(msg["partial"].get<bool>()&&msg.dump().size()<=la::kWebMessageBytes);
    apps.assign(1200,{"player.exe","Music",1,false});
    msg=la::AppListMessage(apps,utf8,[](int){return std::string();});
    assert(msg["partial"].get<bool>()&&msg["apps"].size()==1000);
    apps.clear();
    msg=la::AppListMessage(apps,utf8,icon);
    assert(msg["apps"].empty()&&!msg["partial"].get<bool>());
}
