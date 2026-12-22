#include "content_assets.hpp"
#include "frame_runtime.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing test asset: "+path);
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void checks(const std::string& assets,const std::string& external_patch) {
    const auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    FrameRuntime game(image);game.reset();std::string error;
    const auto before=game.checkpoint();require(bool(before),"Missing reset checkpoint");
    require(!game.decensor_available() && !game.set_decensor(true,error),"Missing optional content admitted");
    require(!game.prepare_decensor({},error) && !game.decensor_available(),"Empty IPS admitted");
    const std::vector<std::uint8_t> empty_patch{'P','A','T','C','H','E','O','F'};
    require(!game.prepare_decensor(empty_patch,error),"Unsupported content admitted");
    require(game.memory().cpu_ram==before->memory.cpu_ram && game.can_continue(),"Invalid content altered game");
    std::vector<std::uint8_t> absent{1,2,3};
    require(!read_decensor_file(assets+"/missing-decensor.ips",absent,error) && absent==std::vector<std::uint8_t>({1,2,3}),
        "Missing file mutated content buffer");
    if(external_patch.empty()){std::cout<<"Optional external patch fixture not supplied\n";return;}
    std::vector<std::uint8_t> patch;require(read_decensor_file(external_patch,patch,error),error);
    require(game.prepare_decensor(patch,error),error);
    require(game.set_decensor(true,error) && game.decensor_enabled(),error);
    require(game.active_assets().program_data()!=image->program_data() &&
        game.active_assets().character_data()!=image->character_data(),"Patch did not replace text and graphics");
    auto broken=patch;broken.pop_back();
    require(!game.prepare_decensor(broken,error) && game.decensor_enabled(),"Content replacement changed active assets");
    // The original and validated content pair must share game continuation,
    // while the selected content stays a host preference across loads/reset.
    std::vector<std::uint8_t> original_save,patched_save;
    require(game.export_save(patched_save,error),error);
    require(game.set_decensor(false,error) && game.export_save(original_save,error),error);
    require(original_save==patched_save,"Presentation setting changed save identity/state");
    require(game.set_decensor(true,error) && game.import_save(original_save,error) && game.decensor_enabled(),error);
    game.reset();require(game.decensor_enabled(),"Reset lost selected content");
    for(unsigned act=0;act<13;++act) {
        require(game.start_act(act,error),"Patched act entry "+std::to_string(act+1)+": "+error);
        for(unsigned tick=0;tick<600;++tick) {
            require(game.update(0).status==golgo13::decomp::NativeStepStatus::Advanced,
                "Patched act update unsupported: "+std::to_string(act+1)+"/"+std::to_string(tick));
        }
    }
    require(game.set_decensor(false,error) && &game.active_assets()==image.get(),"Original assets were not restored");
    const auto state=game.checkpoint();require(game.set_decensor(true,error),error);
    auto replay=std::make_unique<FrameRuntime>(image);replay->reset();
    require(replay->prepare_decensor(patch,error) && replay->set_decensor(true,error) && replay->restore(*state),error);
    for(unsigned tick=0;tick<64;++tick) {
        const auto a=game.update(0),b=replay->update(0);
        require(a.status==b.status && a.status==golgo13::decomp::NativeStepStatus::Advanced &&
            game.memory().cpu_ram==replay->memory().cpu_ram && game.display().pcm()==replay->display().pcm() &&
            game.display().pixels()==replay->display().pixels(),"Patched save continuation differs");
    }
    std::cout<<"External text/graphics patch: 13 act entries, 7800 updates and cross-setting save continuation passed\n";
}
}
int main(int argc,char** argv) {
    try {require(argc==2 || argc==3,"usage: content_test ASSETS [EXTERNAL_IPS]");checks(argv[1],argc==3 ? argv[2] : "");}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
