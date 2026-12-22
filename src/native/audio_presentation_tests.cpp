#include "checkpoint_codec.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace golgo13::native;
using namespace golgo13::decomp;
using golgo::host::AudioRendering;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing audio portability fixture");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void put(std::vector<std::uint8_t>& bytes,std::size_t at,std::uint32_t value){for(unsigned i=0;i<4;++i)bytes[at+i]=static_cast<std::uint8_t>(value>>(8*i));}
void checksum(std::vector<std::uint8_t>& bytes){
    std::uint32_t crc=~0u;for(std::size_t i=36;i<bytes.size();++i){crc^=bytes[i];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^(0xEDB88320u&(0u-(crc&1)));}
    put(bytes,16,~crc);
}
void checks(const std::shared_ptr<const NativeCartridgeImage>& assets){
    auto game=std::make_unique<FrameRuntime>(assets);game->reset();require(game->update(0).status==NativeStepStatus::Advanced,"Audio envelope fixture failed");
    auto canonical=*game->checkpoint();const auto original=encode_checkpoint(canonical,assets->identity());
    auto presentation=std::make_shared<AudioPresentationState>();presentation->mode=AudioRendering::Ym2612;presentation->bytes={1,2,3,4};canonical.audio_presentation=presentation;
    const auto wrapped=encode_checkpoint(canonical,assets->identity());require(wrapped[8]==12,"Optional audio envelope absent");
    FrameCheckpoint decoded;std::string error;require(decode_checkpoint(wrapped,assets->identity(),decoded,error),error.c_str());
    require(decoded.audio_presentation && decoded.audio_presentation->bytes==presentation->bytes,"Opaque audio data was not preserved by codec");
    decoded.audio_presentation.reset();require(encode_checkpoint(decoded,assets->identity())==original,"Audio envelope changed canonical checkpoint bytes");
    const auto reject=[&](std::vector<std::uint8_t> bytes){
        auto output=canonical;const auto before=encode_checkpoint(output,assets->identity());
        require(!decode_checkpoint(bytes,assets->identity(),output,error) && encode_checkpoint(output,assets->identity())==before,
            "Malformed audio envelope accepted or mutated output");
    };
    auto bad=wrapped;bad.back()^=1;reject(bad);
    bad=wrapped;bad[40+8]=12;checksum(bad);reject(bad); // Nested envelopes forbidden, even with outer CRC repaired.
    bad=wrapped;bad[40+original.size()]=0;checksum(bad);reject(bad); // NES is represented by absence.
    bad=wrapped;put(bad,36,65536);checksum(bad);reject(bad);
    bad=wrapped;put(bad,41+original.size(),32769);checksum(bad);reject(bad);
    bad=wrapped;bad.pop_back();put(bad,12,static_cast<std::uint32_t>(bad.size()-36));checksum(bad);reject(bad);
    if(!FrameRuntime::fm_audio_available()) {
        const auto before=encode_checkpoint(*game->checkpoint(),assets->identity());
        require(!game->configure_audio_rendering(AudioRendering::Ym2612,error) &&
            !game->configure_audio_rendering(AudioRendering::Opl3,error) && game->audio_rendering()==AudioRendering::Nes &&
            encode_checkpoint(*game->checkpoint(),assets->identity())==before,"Reduced build admitted FM or changed original state");
        require(game->import_save(wrapped,error) && !game->checkpoint()->audio_presentation,"Reduced build failed to discard optional presentation");
    }
}
void external(const std::shared_ptr<const NativeCartridgeImage>& assets,const std::string& path){
    require(!FrameRuntime::fm_audio_available(),"External portability check must use an FM-free build");
    const auto saved=load(path);FrameCheckpoint expected;std::string error;
    require(decode_checkpoint(saved,assets->identity(),expected,error) && bool(expected.audio_presentation),"Missing real FM save extension");
    expected.audio_presentation.reset();auto game=std::make_unique<FrameRuntime>(assets);
    require(game->import_save(saved,error) && !game->checkpoint()->audio_presentation &&
        encode_checkpoint(*game->checkpoint(),assets->identity())==encode_checkpoint(expected,assets->identity()),"Real FM save changed canonical state on reduced build");
    for(unsigned i=0;i<90;++i)require(game->update(0).status==NativeStepStatus::Advanced,"FM-free continuation failed");
    std::cout<<"Real FM save resumed 90 updates with original PSG and no synthesizer\n";
}
}
int main(int argc,char** argv){try{
    require(argc>=2,"Expected assets and optional full-build FM save files");auto assets=std::make_shared<const NativeCartridgeImage>(load(std::string(argv[1])+"/prg.bin"),load(std::string(argv[1])+"/chr.bin"));
    checks(assets);for(int i=2;i<argc;++i)external(assets,argv[i]);
    std::cout<<"Bounded V12 audio envelope, unchanged canonical saves and transactional rejection passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
