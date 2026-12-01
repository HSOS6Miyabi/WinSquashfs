// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>

namespace archivefs {
namespace ftp_calendar {
constexpr bool leap(unsigned y) noexcept {return y%4==0&&(y%100!=0||y%400==0);}
constexpr unsigned month_days(unsigned y,unsigned m) noexcept {
    constexpr unsigned lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return m==2&&leap(y)?29:lengths[m-1];
}
constexpr std::int64_t before_year(unsigned y) noexcept {
    auto previous=static_cast<std::int64_t>(y)-1;
    return previous*365+previous/4-previous/100+previous/400;
}
constexpr auto epoch=before_year(1970);
}
inline std::optional<std::int64_t> parse_ftp_timestamp(std::string_view value){
    if(value.size()<14)return {};
    auto digits=[](std::string_view s){for(char c:s)if(c<'0'||c>'9')return false;return true;};
    if(!digits(value.substr(0,14)))return {};
    if(value.size()>14&&(value[14]!='.'||value.size()==15||!digits(value.substr(15))))return {};
    auto part=[&](std::size_t pos,std::size_t len){unsigned n=0;for(char c:value.substr(pos,len))n=n*10+static_cast<unsigned>(c-'0');return n;};
    auto y=part(0,4),m=part(4,2),d=part(6,2),h=part(8,2),min=part(10,2),s=part(12,2);
    if(y<1601||m<1||m>12||d<1||d>ftp_calendar::month_days(y,m)||h>23||min>59||s>60)return {};
    auto days=ftp_calendar::before_year(y)-ftp_calendar::epoch+d-1;
    for(unsigned i=1;i<m;++i)days+=ftp_calendar::month_days(y,i);
    auto seconds=days*86400+h*3600+min*60+s;
    if(seconds>253402300799LL)return {};
    return seconds;
}
inline std::string format_ftp_timestamp(std::int64_t value){
    if(value< -11644473600LL||value>253402300799LL)throw std::out_of_range("FTP timestamp outside Windows calendar range");
    auto days=value/86400,second=value%86400;
    if(second<0){--days;second+=86400;}
    days+=ftp_calendar::epoch;
    unsigned lo=1601,hi=10000;
    while(lo+1<hi){auto mid=lo+(hi-lo)/2;if(ftp_calendar::before_year(mid)<=days)lo=mid;else hi=mid;}
    days-=ftp_calendar::before_year(lo);
    unsigned m=1;
    while(days>=ftp_calendar::month_days(lo,m)){days-=ftp_calendar::month_days(lo,m);++m;}
    char result[15]{};
    int n=std::snprintf(result,sizeof(result),"%04u%02u%02u%02u%02u%02u",lo,m,static_cast<unsigned>(days+1),
        static_cast<unsigned>(second/3600),static_cast<unsigned>((second/60)%60),static_cast<unsigned>(second%60));
    if(n!=14)throw std::runtime_error("Cannot format FTP timestamp");
    return result;
}
}
