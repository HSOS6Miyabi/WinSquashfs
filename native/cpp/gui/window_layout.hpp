// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>

namespace archivefs::window_layout {
inline constexpr int preferred_width_dip=1600;
inline constexpr int preferred_height_dip=1000;
inline constexpr int maximum_width_dip=1840;
inline constexpr int maximum_height_dip=1120;
inline constexpr int expanded_navigation_width_dip=1280;

constexpr int physical_extent(int dip,unsigned dpi){
    return static_cast<int>((static_cast<long long>(dip)*(dpi?dpi:96)+48)/96);
}

constexpr int initial_window_extent(int available,unsigned dpi,int preferred_dip,int maximum_dip){
    if(available<=0)return 0;
    const auto proportional=static_cast<int>((static_cast<long long>(available)*9+5)/10);
    return std::min(available,std::clamp(proportional,
        physical_extent(preferred_dip,dpi),physical_extent(maximum_dip,dpi)));
}

constexpr int initial_width(int available,unsigned dpi){
    return initial_window_extent(available,dpi,preferred_width_dip,maximum_width_dip);
}

constexpr int initial_height(int available,unsigned dpi){
    return initial_window_extent(available,dpi,preferred_height_dip,maximum_height_dip);
}

static_assert(initial_width(1920,96)==1728);
static_assert(initial_width(2560,96)==1840);
static_assert(initial_width(3840,96)==1840);
static_assert(initial_width(3840,192)==3456);
static_assert(initial_width(2560,120)==2300);
static_assert(initial_width(1920,120)==1920);
static_assert(initial_width(1920,144)==1920);
static_assert(initial_width(1366,96)==1366);
static_assert(initial_width(1024,120)==1024);
static_assert(initial_width(600,96)==600);
static_assert(initial_width(1920,0)==1728);
static_assert(initial_width(0,96)==0);
static_assert(initial_height(1040,96)==1000);
static_assert(initial_height(1400,96)==1120);
static_assert(initial_height(2160,192)==2000);
static_assert(initial_height(728,96)==728);
}
