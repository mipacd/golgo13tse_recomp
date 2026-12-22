// Developer-only connected encounter trace; no scripted state injection.
#include "frame_runtime.hpp"
#include "sidescroll_frame.hpp"
#include "test_dialogue_input.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
std::vector<std::uint8_t> bytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Missing dialogue probe assets");
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
}
int main(int argc, char** argv) { try {
    if (argc < 3 || argc > 5) throw std::runtime_error("Expected assets/output/[act 1..13]/[viewport 0..2]");
    const std::filesystem::path assets=argv[1], output=argv[2];
    std::filesystem::create_directories(output);
    auto image=std::make_shared<const NativeCartridgeImage>(bytes(assets/"prg.bin"),bytes(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image);
    SideScrollFrame wide(golgo::host::AspectRatio::Wide21x9); TileFrame native;
    game->set_sidescroll_output(&wide); game->set_tile_output(&native,false);
    game->configure_screen_fill(true);
    std::string error;
    const unsigned act=argc>=4 ? std::stoul(argv[3]) : 13;
    const unsigned aspect=argc==5 ? std::stoul(argv[4]) : 0;
    if(aspect>2)throw std::runtime_error("Invalid dialogue viewport");
    game->configure_actor_viewport(static_cast<ViewportAspect>(aspect));
    if (!act || act>13) throw std::runtime_error("Invalid dialogue act");
    GameplayRules rules;rules.health=CounterProtection::Infinite;
    rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    game->configure_gameplay_rules(rules);
    if (!game->start_act(act-1,error)) throw std::runtime_error(error);
    std::ofstream trace(output/"dialogue.tsv");
    trace << "tick\tbank\tphase\troom\troute\tppu_step\tstage\tscript\tmapper_chr0\tmapper_chr1\tshadow_chr0\tshadow_chr1\tcontrol\ttemporary\tfine_x\tcoarse\tfine\tvalid\tpalette\n";
    bool saved=false;
    for (unsigned tick=0;tick<18000;++tick) {
        auto result=game->update(test::dialogue_input(game->session().scene(),tick));
        if (result.status!=NativeStepStatus::Advanced) throw std::runtime_error("Native dialogue route stopped");
        const auto& scene=game->session().scene(); const auto& room=scene.rooms().state();
        const auto& encounter=scene.encounters().state(); const auto& mapper=game->memory().mapper;
        const auto device=game->display().snapshot();
        const bool valid=!wide.bands().empty() && wide.bands().front().background_valid;
        if ((tick>=255 && tick<=390) || (result.route==3 && result.phase==3)) {
            trace<<tick<<'\t'<<unsigned(result.route)<<'\t'<<unsigned(result.phase)<<'\t'<<unsigned(result.room)<<'\t'
                <<unsigned(encounter.route)<<'\t'<<unsigned(encounter.ppu_transition_state)<<'\t'
                <<unsigned(encounter.frame_stage)<<'\t'<<unsigned(encounter.script_state)<<'\t'
                <<unsigned(mapper.chr_zero)<<'\t'<<unsigned(mapper.chr_one)<<'\t'
                <<unsigned(room.chr_bank_zero)<<'\t'<<unsigned(room.chr_bank_one)<<'\t'
                <<unsigned(device.registers.control)<<'\t'<<device.registers.temporary_address<<'\t'
                <<unsigned(device.registers.fine_x)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'
                <<unsigned(room.fine_scroll)<<'\t'<<valid<<'\t';
            for(auto color:device.video.palette)trace<<unsigned(color)<<',';
            trace<<'\n';
        }
        if (result.route==3 && result.phase==3 && !saved) {
            std::vector<std::uint8_t> save;
            if (!game->export_save(save,error)) throw std::runtime_error(error);
            std::ofstream file(output/"dialogue-entry.g13s",std::ios::binary);
            file.write(reinterpret_cast<const char*>(save.data()),save.size()); saved=true;
        }
        if (saved && result.route==0 && result.phase==3) break;
    }
    const auto& end=game->session().scene();const auto& end_room=end.rooms().state();
    std::cout<<"End bank="<<unsigned(end.opening().state().prg_bank_shadow)<<" phase="<<unsigned(end.phase())<<" room="<<unsigned(end_room.active_room)
        <<" camera="<<unsigned(end_room.coarse_scroll)*256+end_room.fine_scroll<<" player="<<unsigned(end.sprites().state().sprites[14].x)<<'\n';
    if (!saved || !trace) throw std::runtime_error("Connected dialogue not observed");
    std::cout<<"Connected Act "<<act<<" dialogue entered and returned; storage trace/save retained\n";
} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;} }
