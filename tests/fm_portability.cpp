#include "ymfm.h"
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

template<class T> void roundtrip() {
    if constexpr(sizeof(T)==4) {
        const T original=std::is_signed<T>::value ? static_cast<T>(-123456) : static_cast<T>(0xfedcba98u);
        T fields[2]{original,static_cast<T>(42)};
        std::vector<std::uint8_t> bytes;
        ymfm::ymfm_saved_state save(bytes,true);save.save_restore(fields);
        if(bytes.size()!=8)throw std::runtime_error("Integral state changed byte width");
        const auto bits=static_cast<std::uint32_t>(original);
        for(unsigned i=0;i<4;++i)
            if(bytes[i]!=((bits>>(8*i))&255))throw std::runtime_error("Integral state changed byte order");
        T restored[2]{};ymfm::ymfm_saved_state load(bytes,false);load.save_restore(restored);
        if(restored[0]!=original || restored[1]!=42)throw std::runtime_error("Integral state did not round-trip");
    }
}

int main(){try{
    roundtrip<int>();roundtrip<unsigned int>();roundtrip<long>();roundtrip<unsigned long>();
    std::cout<<"Four-byte FM state format and distinct integral spellings passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
