// Development-only native save continuation diagnostic. No CPU interpreter,
// external capture adapter or direct gameplay-state edits are used here.
#include "frame_runtime.hpp"
#include "display_palette.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <tuple>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
std::vector<std::uint8_t> bytes(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot read "+path.string());
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void image(const std::filesystem::path& path,const FrameDevices& display) {
    std::ofstream file(path,std::ios::binary);file<<"P6\n256 240\n255\n";
    for(auto index:display.pixels()) {
        const auto color=display_palette[index&511];
        const char rgb[]{char(color>>16),char(color>>8),char(color)};file.write(rgb,3);
    }
    if(!file)throw std::runtime_error("Cannot write image");
}
}
int main(int argc,char** argv) {try {
    if(argc<5 || argc>7)throw std::runtime_error("Expected assets/save/output/updates/[idle|retry|retry-held]/[normal|hard]");
    const std::filesystem::path assets=argv[1],output=argv[3];
    const auto limit=std::stoul(argv[4]);const std::string policy=argc>=6 ? argv[5] : "idle";
    const std::string difficulty=argc==7 ? argv[6] : "normal";
    if(!limit || (policy!="idle" && policy!="retry" && policy!="retry-held") || (difficulty!="normal" && difficulty!="hard"))throw std::runtime_error("Invalid continuation policy");
    const auto data=std::make_shared<const NativeCartridgeImage>(bytes(assets/"prg.bin"),bytes(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(data);std::string error;
    if(!game->import_save(bytes(argv[2]),error))throw std::runtime_error(error);
    GameplayRules rules;rules.difficulty=difficulty=="hard" ? Difficulty::Hard : Difficulty::Normal;
    if(!game->configure_gameplay_rules(rules))throw std::runtime_error("Cannot set difficulty");
    std::filesystem::create_directories(output);std::ofstream events(output/"events.tsv");
    if(!events)throw std::runtime_error("Cannot write events");
    events<<"tick\tupdates\tbank\tphase\troom\topening_frame\thealth\tammo\tchr0\tchr1\tcontrol\tinput\n";
    std::tuple<unsigned,unsigned,unsigned,unsigned,unsigned,unsigned> previous{999,999,999,999,999,999};
    for(unsigned tick=0;tick<limit;++tick) {
        const unsigned input=(policy=="retry" && (tick&7)==0) || (policy=="retry-held" && tick<40) ? 8 : 0;
        if(game->update(static_cast<std::uint8_t>(input)).status!=NativeStepStatus::Advanced)
            throw std::runtime_error("Native continuation rejected at "+std::to_string(tick));
        const auto& scene=game->session().scene();const auto& ram=game->memory().cpu_ram;
        const auto& mapper=game->memory().mapper;
        const auto state=std::make_tuple(unsigned(ram[0xfb]),unsigned(ram[0x14]),unsigned(ram[0x17]),
            unsigned(scene.opening().state().frame_index),unsigned(mapper.chr_zero),unsigned(mapper.chr_one));
        if(state!=previous || tick%60==0) {
            events<<tick<<'\t'<<game->session().execution().completed_interrupts<<'\t'<<unsigned(ram[0xfb])<<'\t'<<unsigned(ram[0x14])
                <<'\t'<<unsigned(ram[0x17])<<'\t'<<unsigned(scene.opening().state().frame_index)<<'\t'<<(ram[0x38]+256*ram[0x39])
                <<'\t'<<(ram[0x3a]+256*ram[0x3b])<<'\t'<<unsigned(mapper.chr_zero)<<'\t'<<unsigned(mapper.chr_one)
                <<'\t'<<unsigned(mapper.control)<<'\t'<<input<<'\n';
        }
        if(tick%60==0 || state!=previous || tick+1==limit)image(output/("frame-"+std::to_string(tick)+".ppm"),game->display());
        previous=state;
    }
    std::vector<std::uint8_t> save;if(!game->export_save(save,error))throw std::runtime_error(error);
    std::ofstream file(output/"final.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(save.data()),save.size());
    if(!file)throw std::runtime_error("Cannot retain continuation save");
    std::cout<<limit<<" native updates completed; events, images and final save retained\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
