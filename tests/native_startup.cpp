#include "native_startup.hpp"
#include "native_session.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::decomp;
#include "native_startup_fixture.hpp"

int main(int argc,char** argv) {
    try {
        check(argc==2,"expected ROM path"); const auto rom=bytes(argv[1]);
        check(rom.size()==262160 && rom[4]==8 && rom[5]==16 && !(rom[6]&4),"unexpected ROM");
        reference::hw_cart.prg.assign(rom.begin()+16,rom.begin()+16+131072);
        reference::hw_cart.chr.assign(rom.begin()+16+131072,rom.end());
        image=std::make_shared<const NativeCartridgeImage>(reference::hw_cart.prg,reference::hw_cart.chr);
        for(unsigned alignment=0;alignment<4;++alignment) for(unsigned pattern=0;pattern<4;++pattern) {
            reset_startup(alignment,pattern); complete_boot();
        }
        interrupts_and_rejections();
        std::cout<<boots<<" timed cold boots; "<<blocks<<" CPU/device block comparisons; "<<trace_events
                 <<" ordered physical access/cycle events; "<<snapshots<<" paired snapshot resumes; "<<interrupts
                 <<" interrupt entries; 4 code admission and 3 invalid-state rejections\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
