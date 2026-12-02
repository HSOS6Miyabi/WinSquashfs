// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace archivefs {
// Private METHOD_BUFFERED control code, requiring a read-access source handle.
// WinFsp forwards only customer-defined device controls, not native ODX FSCTLs.
inline constexpr std::uint32_t remote_control_code=(0x8000u<<16)|(1u<<14)|(0x901u<<2);
// These private controls use the fixed-width offload request layout. They
// exercise the same handler on stock WinFsp without modifying its driver.
inline constexpr std::uint32_t remote_offload_read_control=(0x8000u<<16)|(1u<<14)|(0x902u<<2);
inline constexpr std::uint32_t remote_offload_write_control=(0x8000u<<16)|(2u<<14)|(0x903u<<2);
using RemoteOffloadToken=std::array<std::uint8_t,512>;
struct alignas(8) RemoteOffloadReadInput {
    std::uint32_t size=32,flags=0,ttl_ms=0,reserved=0;
    std::uint64_t offset=0,length=0;
};
struct alignas(8) RemoteOffloadReadOutput {
    std::uint32_t size=528,flags=0;
    std::uint64_t length=0;
    RemoteOffloadToken token{};
};
struct alignas(8) RemoteOffloadWriteInput {
    std::uint32_t size=544,flags=0;
    std::uint64_t offset=0,length=0,transfer_offset=0;
    RemoteOffloadToken token{};
};
struct alignas(8) RemoteOffloadWriteOutput {
    std::uint32_t size=16,flags=0;
    std::uint64_t length=0;
};
static_assert(sizeof(RemoteOffloadReadInput)==32&&sizeof(RemoteOffloadReadOutput)==528);
static_assert(sizeof(RemoteOffloadWriteInput)==544&&sizeof(RemoteOffloadWriteOutput)==16);
enum class RemoteCommand : std::uint32_t { copy=1,retry=2,discard=3 };
struct RemoteControl {
    RemoteCommand command;
    bool replace=false;
    std::u16string destination;
};
inline std::vector<std::byte> encode_remote_control(RemoteCommand command,std::u16string_view destination={},bool replace=false){
    if(destination.size()>6000||destination.find(u'\0')!=destination.npos||
       (command==RemoteCommand::copy?destination.empty():!destination.empty()||replace))
        throw std::invalid_argument("Invalid remote control request");
    std::vector<std::byte> out;out.reserve(16+destination.size()*2);
    auto u32=[&](std::uint32_t n){for(unsigned i=0;i<4;++i)out.push_back(static_cast<std::byte>((n>>(8*i))&255));};
    u32(1);u32(static_cast<std::uint32_t>(command));u32(replace?1:0);u32(static_cast<std::uint32_t>(destination.size()));
    for(auto c:destination){out.push_back(static_cast<std::byte>(c&255));out.push_back(static_cast<std::byte>(c>>8));}
    return out;
}
inline RemoteControl decode_remote_control(std::span<const std::byte> bytes){
    if(bytes.size()<16||bytes.size()>12016)throw std::invalid_argument("Invalid remote control size");
    auto u32=[&](std::size_t at){std::uint32_t n=0;for(unsigned i=0;i<4;++i)n|=std::to_integer<std::uint32_t>(bytes[at+i])<<(8*i);return n;};
    auto version=u32(0),op=u32(4),flags=u32(8),count=u32(12);
    if(version!=1||op<1||op>3||flags>1||count!=(bytes.size()-16)/2||bytes.size()!=16+2ULL*count)
        throw std::invalid_argument("Invalid remote control header");
    RemoteControl result{static_cast<RemoteCommand>(op),flags==1,{}};
    for(std::size_t i=0;i<count;++i)result.destination+=static_cast<char16_t>(std::to_integer<unsigned>(bytes[16+2*i])|(std::to_integer<unsigned>(bytes[17+2*i])<<8));
    (void)encode_remote_control(result.command,result.destination,result.replace);
    return result;
}
}
