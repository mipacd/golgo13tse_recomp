#include "rom_loader.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
void rejected(std::vector<std::uint8_t> bytes,const char* expected){
    try{decode_cartridge_rom(bytes);throw std::logic_error("Bad ROM accepted");}
    catch(const std::runtime_error& e){require(std::string(e.what()).find(expected)!=std::string::npos,"Wrong ROM validation error");}
}
}
int main(int argc,char** argv){try{
    std::vector<std::uint8_t> bytes(16+262144);bytes[0]='N';bytes[1]='E';bytes[2]='S';bytes[3]=26;bytes[4]=8;bytes[5]=16;bytes[6]=16;
    rejected({},"iNES");auto bad=bytes;bad[0]=0;rejected(bad,"iNES");
    bad=bytes;bad[6]|=4;rejected(bad,"Trainer");bad=bytes;bad[6]=32;rejected(bad,"layout");
    bad=bytes;bad[4]=7;rejected(bad,"layout");bad=bytes;bad[7]=8;rejected(bad,"layout");
    bad=bytes;bad.pop_back();rejected(bad,"truncated");bad=bytes;bad.push_back(0);rejected(bad,"trailing");
    rejected(bytes,"revision");
    if(argc==2){
        const auto path=std::filesystem::u8path(argv[1]);const auto original=load_cartridge_rom(path);
        std::ifstream s(path,std::ios::binary);bytes={std::istreambuf_iterator<char>(s),{}};
        bytes[8]=17;bytes[9]=1; // Different dump metadata, same supported assets.
        const auto metadata=decode_cartridge_rom(bytes);
        require(original->program_data()==metadata->program_data() && original->character_data()==metadata->character_data(),"ROM metadata changed extracted assets");
        require(find_cartridge_rom(path.parent_path())==path,"Preferred ROM discovery failed");
    }
    std::cout<<"ROM bounds, format, revision and optional real-ROM compatibility passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
