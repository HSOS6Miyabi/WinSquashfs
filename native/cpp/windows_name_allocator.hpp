// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace archivefs {
// The callback accepts an unused name and may reserve it. Names are assigned
// monotonically within one directory enumeration.
template<class Less>
class WindowsNameAllocator {
public:
    explicit WindowsNameAllocator(std::uint64_t first_suffix=1):first_suffix_(first_suffix){}

    template<class Available>
    std::u16string allocate(std::u16string base,Available&& available){
        if(available(base))return base;
        auto& next=next_suffix_.try_emplace(base,first_suffix_).first->second;
        for(;;){
            auto candidate=base+u"~";
            const auto digits=std::to_string(next++);
            candidate.append(digits.begin(),digits.end());
            if(available(candidate))return candidate;
        }
    }
private:
    const std::uint64_t first_suffix_;
    std::map<std::u16string,std::uint64_t,Less> next_suffix_;
};
}
