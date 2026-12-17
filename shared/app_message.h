#pragma once

#include "web_limits.h"
#include "../third_party/json/json.hpp"
#include <string>
#include <utility>

namespace la {

// A scan must fit in one WebView message. Reserve space for every available
// name first, then load icons in playback order with the remaining budget.
// A failed/oversize icon should never make the entire app picker disappear.
template<class Apps,class Utf8,class Icon>
nlohmann::json AppListMessage(const Apps& apps,Utf8 utf8,Icon icon)
{
    using Json=nlohmann::json;
    Json message={{"type","apps"},{"apps",Json::array()},{"partial",false}};
    auto& rows=message["apps"];
    size_t left=kWebMessageBytes-message.dump().size();
    for (const auto& app:apps) {
        if (rows.size()>=1000) break; // WebView's own list limit
        auto exe=utf8(app.exe);
        auto label=utf8(app.display);
        if (label.size()>512) label=exe; // Unusually long version metadata.
        Json row={{"exe",std::move(exe)},{"display",std::move(label)},
                  {"pid",app.pid},{"playing",app.playing},{"icon",""}};
        const auto bytes=row.dump().size()+(rows.empty()?0:1);
        if (bytes>left) break;
        rows.push_back(std::move(row));
        left-=bytes;
    }
    if (rows.size()!=apps.size()) message["partial"]=true;
    for (size_t i=0;i<rows.size()&&left>=24;++i) {
        auto url=icon(apps[i].pid);
        if (url.empty()||url.size()>left) continue;
        // Account for JSON escaping; the initial empty quotes are included.
        const auto extra=Json(url).dump().size()-2;
        if (extra<=left) {
            rows[i]["icon"]=std::move(url);
            left-=extra;
        }
    }
    return message;
}

} // namespace la
