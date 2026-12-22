#include "save_files.hpp"
#include "checkpoint_codec.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool v,const char* message){if(!v)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary);require(bool(f),"missing save test data");
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void checks(const std::filesystem::path& assets,const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    for(const auto* name:{"native-slot-01.g13s","native-slot-01.g13s.bak","native-slot-01.g13s.tmp","native-slot-02.g13s"})
        std::filesystem::remove(directory/name);
    auto program=read(assets/"prg.bin"),characters=read(assets/"chr.bin");
    const auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(program,characters);
    FrameRuntime source(image);source.reset();NativeFileSaves files(source,directory);std::string error;
    require(!files.exists(1) && !files.exists(51),"unexpected save slots");
    for(unsigned i=0;i<60;++i)require(source.update(0).status==golgo13::decomp::NativeStepStatus::Advanced,"save source stopped");
    require(files.save(1,error) && files.exists(1),"native file write failed");
    const auto first=source.checkpoint();
    for(unsigned i=0;i<17;++i)source.update(0);
    require(files.save(1,error),"native save replacement failed");
    FrameRuntime restored(image);NativeFileSaves restored_files(restored,directory);
    require(restored_files.load(1,error) && restored.session().execution().completed_interrupts==77,"fresh-instance file load failed");
    for(unsigned i=0;i<32;++i) {
        const auto a=source.update(0x80),b=restored.update(0x80);
        require(a.status==b.status && a.frame==b.frame && source.memory().cpu_ram==restored.memory().cpu_ram &&
            source.display().pixels()==restored.display().pixels() && source.display().pcm()==restored.display().pcm(),
            "native file changed game/video/audio continuation");
    }
    std::filesystem::remove(directory/"native-slot-01.g13s");
    require(restored_files.exists(1) && restored_files.load(1,error) &&
        restored.session().execution().completed_interrupts==first->session.execution.completed_interrupts,
        "interrupted replacement did not recover backup");
    {std::ofstream bad(directory/"native-slot-01.g13s",std::ios::binary);bad<<"broken";}
    require(restored_files.load(1,error),"invalid primary did not recover valid backup");
    const auto before=restored.checkpoint();
    require(!restored_files.load(50,error) && !restored_files.load(51,error) &&
        restored.session().execution()==before->session.execution,"missing slot changed game");
    std::vector<char> oversized(maximum_native_save_bytes+1);
    {std::ofstream bad(directory/"native-slot-02.g13s",std::ios::binary);bad.write(oversized.data(),oversized.size());}
    require(!restored_files.load(2,error) && restored.memory().cpu_ram==before->memory.cpu_ram,"oversized save admitted");
    FrameRuntime different_rate(image);different_rate.configure_audio(48000);NativeFileSaves rate_files(different_rate,directory);
    require(!rate_files.load(1,error) && !different_rate.session().execution().initialized,"mismatched output rate admitted");
    characters[1]^=1;const auto other_image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(program,characters);
    require(other_image->identity()!=image->identity(),"changed CHR did not change save identity");
    FrameRuntime other(other_image);NativeFileSaves other_files(other,directory);
    require(!other_files.load(1,error) && !other.session().execution().initialized,"different assets admitted");
    std::cout<<"Native file replacement, backup recovery, fresh-instance continuation, slot bounds, asset/rate rejection passed\n";
}
}
int main(int argc,char** argv) {
    try {
        require(argc>=3,"expected assets, save directory and optional external native saves");checks(argv[1],argv[2]);
        if(argc>3) {
            const auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(
                read(std::filesystem::path(argv[1])/"prg.bin"),read(std::filesystem::path(argv[1])/"chr.bin"));
            for(int i=3;i<argc;++i) {
                const auto bytes=read(argv[i]);FrameRuntime game(image);std::string error;
                require(game.import_save(bytes,error),"external native save rejected");
                std::vector<std::uint8_t> encoded;
                FrameCheckpoint expected;
                require(decode_checkpoint(bytes,image->identity(),expected,error),"external native save codec rejected");
                require(game.export_save(encoded,error) && encoded==encode_checkpoint(expected,image->identity()),
                    "external save changed on host roundtrip/migration");
                const auto frame=game.session().execution().completed_interrupts;
                for(unsigned tick=0;tick<16;++tick)require(game.update(0).status==golgo13::decomp::NativeStepStatus::Advanced,
                    "external native save did not continue");
                require(game.session().execution().completed_interrupts==frame+16,"external save lost frame counter");
                std::cout<<"External save "<<argv[i]<<" roundtrip bytes="<<bytes.size()<<" initial_update="<<frame<<" continued=16\n";
            }
        }
    }
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
