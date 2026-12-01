// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>

namespace archivefs {
inline std::optional<std::int64_t> parse_ftp_timestamp(std::string_view value){
    using namespace std::chrono;
    if(value.size()<14)return {};
    auto digits=[](std::string_view s){for(char c:s)if(c<'0'||c>'9')return false;return true;};
    if(!digits(value.substr(0,14)))return {};
    if(value.size()>14&&(value[14]!='.'||value.size()==15||!digits(value.substr(15))))return {};
    auto part=[&](std::size_t pos,std::size_t len){unsigned n=0;for(char c:value.substr(pos,len))n=n*10+static_cast<unsigned>(c-'0');return n;};
    auto y=part(0,4),h=part(8,2),m=part(10,2),s=part(12,2);
    auto day=year{static_cast<int>(y)}/month{part(4,2)}/std::chrono::day{part(6,2)};
    if(y<1601||!day.ok()||h>23||m>59||s>60)return {};
    return duration_cast<seconds>((sys_days{day}+hours{h}+minutes{m}+seconds{s}).time_since_epoch()).count();
}
inline std::string format_ftp_timestamp(std::int64_t value){
    using namespace std::chrono;
    if(value< -11644473600LL||value>253402300799LL)throw std::out_of_range("FTP timestamp outside Windows calendar range");
    auto t=sys_seconds{seconds{value}};
    auto d=floor<days>(t);
    year_month_day calendar{d};
    hh_mm_ss time{t-d};
    char result[15]{};
    int n=std::snprintf(result,sizeof(result),"%04d%02u%02u%02d%02d%02d",
        static_cast<int>(calendar.year()),static_cast<unsigned>(calendar.month()),static_cast<unsigned>(calendar.day()),
        static_cast<int>(time.hours().count()),static_cast<int>(time.minutes().count()),static_cast<int>(time.seconds().count()));
    if(n!=14)throw std::runtime_error("Cannot format FTP timestamp");
    return result;
}
}
