// No real relay or credentials. Exercise the same native bridge used by app.js.
#include "common.h"
#include "teamspeak/public_definitions.h"
#include "teamlog/logtypes.h"
#include "share_bridge.h"
#include "../third_party/json/json.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>

using Json=nlohmann::json;
static char server[]="2001:db8::1";
int main(){
    assert(CreateDirectoryW(L"bridge-test",nullptr));
    TS3Functions api{};
    api.getCurrentServerConnectionHandlerID=[]()->uint64{return 10;};
    api.getConnectionStatus=[](uint64,int* v)->unsigned int{*v=STATUS_CONNECTION_ESTABLISHED;return 0;};
    api.getClientID=[](uint64,anyID* id)->unsigned int{*id=5;return 0;};
    api.getChannelOfClient=[](uint64,anyID,uint64* id)->unsigned int{*id=7;return 0;};
    api.getConnectionVariableAsString=[](uint64,anyID,size_t,char** target)->unsigned int{*target=server;return 0;};
    api.freeMemory=[](void*)->unsigned int{return 0;};
    la::TS3ScreenInitialize(api,"test",L"bridge-test");
    Json last;
    la::ShareBridgeSetEmitter([&](std::string msg){last=Json::parse(msg);});
    auto network=[](){return Json::parse(la::ShareBridgeContextJson())["networkConfig"];};
    const auto initial=network();
    assert(initial["turnUrls"][0]=="turn:[2001:db8::1]:21113?transport=udp");
    assert(initial["stunUrls"][0]=="stun:[2001:db8::1]:21113");
    assert(initial["automaticTurn"]==true);
    const auto scope=initial["observedTargetScope"].get<std::string>();
    assert(!scope.empty());
    const auto fixture="not-a-real-password";
    Json conf={{"turnUrls",Json::array()},{"stunUrls",Json::array()},
               {"turnUsername","fixture"},{"turnCredential",fixture},{"iceTransportPolicy","relay"}};
    Json request={{"type","saveNetworkConfig"},{"config",conf},{"credentialEdited",true},{"observedTargetScope",scope}};
    la::ShareBridgeHandleMessage(request.dump());
    if(last["type"]=="error")std::puts("native save returned error");
    assert(last["type"]=="bootstrap"&&last["networkSaved"]==true);
    auto oversized=request;
    oversized["config"]["turnCredential"]=std::string(2049,'x');
    la::ShareBridgeHandleMessage(oversized.dump());
    assert(last["type"]=="error");
    auto saved=network();
    assert(saved["turnCredential"]==fixture&&saved["automaticTurn"]==true&&saved["iceTransportPolicy"]=="relay");
    std::ifstream file("bridge-test/ts3-share-network.json");
    const std::string raw((std::istreambuf_iterator<char>(file)),{});
    assert(!raw.empty()&&raw.find(fixture)==std::string::npos);
    server[sizeof(server)-2]='2';
    auto changed=network();
    assert(changed["turnCredential"]==""&&changed["credentialScopeInvalid"]==true);
    la::ShareBridgeHandleMessage(request.dump());
    assert(last["type"]=="error");
    server[sizeof(server)-2]='1';
    assert(network()["turnCredential"]==fixture);
    la::ShareBridgeSetEmitter({});
    la::TS3ScreenShutdown();
    std::puts("PASS native bootstrap, IPv6 automatic relay, DPAPI roundtrip, scope invalidation, stale save rejection");
}
