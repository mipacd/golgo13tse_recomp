#include "noise_sequence.hpp"
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
int main() {
    try {
        std::uint64_t checks=0;
        for(unsigned mode=0;mode<2;++mode)for(unsigned seed=0;seed<32768;++seed) {
            unsigned expected=seed;
            // Every possible register state and every output-sample edge count
            // at supported rates, plus the 32-edge block's longer composition.
            for(unsigned count=0;count<=128;++count) {
                if(advance_noise_sequence(static_cast<std::uint16_t>(seed),mode!=0,count)!=expected)
                    throw std::runtime_error("Noise jump differs from serial feedback shifts");
                const unsigned feedback=((expected&1)^((expected>>(mode ? 6 : 1))&1));
                expected=(expected>>1)|(feedback<<14);++checks;
            }
        }
        static_assert(sizeof(noise_detail::jumps)==7680,"Noise lookup footprint changed");
        constexpr unsigned periods[]{4,8,16,32,64,96,128,160,202,254,380,508,762,1016,2034,4068};
        std::uint64_t timers=0;
        for(unsigned index=0;index<16;++index)for(unsigned initial=1;initial<=4068;++initial) {
            unsigned serial=initial,edges=0;
            for(unsigned ticks=0;ticks<=224;++ticks) {
                std::uint32_t remaining=initial;
                if(advance_noise_timer(ticks,index,remaining)!=edges || remaining!=serial)
                    throw std::runtime_error("Noise timer differs from serial countdown/reload");
                if(--serial==0){serial=periods[index];++edges;}++timers;
            }
        }
        std::cout<<"Exact noise sequence comparisons="<<checks<<" table_bytes="<<sizeof(noise_detail::jumps)<<'\n';
        std::cout<<"Exact noise timer comparisons="<<timers<<'\n';
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
