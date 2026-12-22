#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
namespace golgo::host {
// Apply IPS to a copy, so malformed input never partially changes content.
// Cartridge shape is fixed: patches may replace bytes but cannot resize it.
inline bool apply_ips(const std::vector<std::uint8_t>& patch,const std::vector<std::uint8_t>& source,std::vector<std::uint8_t>& output,std::string& error) {
 const auto fail=[&](){error="INVALID DECENSOR.IPS";return false;};
 if(patch.size()<8 || !std::equal(patch.begin(),patch.begin()+5,"PATCH"))return fail();
 auto result=source;std::size_t cursor=5;
 const auto take=[&](unsigned size,unsigned& value){if(patch.size()-cursor<size)return false;value=0;while(size--)value=(value<<8)|patch[cursor++];return true;};
 while(cursor<patch.size()) {
  unsigned offset=0,length=0;if(!take(3,offset))return fail();
  if(offset==0x454f46){if(cursor!=patch.size()){unsigned final_size=0;if(!take(3,final_size) || final_size!=source.size() || cursor!=patch.size())return fail();}output=std::move(result);error.clear();return true;}
  if(!take(2,length))return fail();
  if(length){if(offset>result.size() || length>result.size()-offset || length>patch.size()-cursor)return fail();std::copy_n(patch.begin()+cursor,length,result.begin()+offset);cursor+=length;}
  else {unsigned count=0,value=0;if(!take(2,count) || !count || !take(1,value) || offset>result.size() || count>result.size()-offset)return fail();std::fill_n(result.begin()+offset,count,static_cast<std::uint8_t>(value));}
 }
 return fail();
}
}
