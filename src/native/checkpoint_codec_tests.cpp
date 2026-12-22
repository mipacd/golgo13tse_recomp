#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void little(std::vector<std::uint8_t>& bytes,unsigned at,std::uint32_t value) {
    for(unsigned i=0;i<4;++i)bytes[at+i]=static_cast<std::uint8_t>(value>>(i*8));
}
// Repair integrity after a deliberate structural mutation, so those tests
// reach the field decoder rather than stopping at the checksum gate.
void repair(std::vector<std::uint8_t>& bytes) {
    little(bytes,12,static_cast<std::uint32_t>(bytes.size()-36));
    std::uint32_t crc=~0u;
    for(std::size_t at=36;at<bytes.size();++at) {
        crc^=bytes[at];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1) ? 0xEDB88320u : 0);
    }
    little(bytes,16,~crc);
}
void checks(const std::string& directory) {
    const SaveAssetIdentity assets{0x0123456789ABCDEFull,0xFEDCBA9876543210ull};
    FrameCheckpoint state;state.session.execution.initialized=true;
    state.session.execution.completed_interrupts=0xFEDCBA9876543210ull;
    state.session.scene.room_code_zero_action.cpu_x_after_object=0xDF;
    state.session.scene.pan_zoom.cpu_x_known=true;state.session.scene.pan_zoom.camera.delta_x=99;
    state.session.scene.opening.pending_scene[3]=0xD7;
    state.session.scene.audio.stack_spill.retain(0,0xAB);
    state.session.scene.audio.stack_spill.retain(0x7FF,0xCD);
    require(state.session.scene.encounter.palette_fade_spill.retain(0x0460,0) &&
        state.session.scene.encounter.palette_fade_spill.retain(0x0542,0x89),"palette spill boundary rejected");
    require(!state.session.scene.encounter.palette_fade_spill.retain(0x0543,1),"palette spill accepted invalid address");
    require(state.session.scene.encounter.transition_capture_spill.retain(0x0488,0x91) &&
        state.session.scene.encounter.transition_capture_spill.retain(0x053F,0),"capture spill boundary rejected");
    require(!state.session.scene.encounter.transition_capture_spill.retain(0x0487,1),"capture spill accepted invalid address");
    state.devices.sound=PsgAudio(32000).snapshot();
    state.devices.sound.filter.high90_input=0.125f;state.devices.sound.filter.low_output=-0.25f;
    state.devices.audio_fraction=600987;
    const auto bytes=encode_checkpoint(state,assets);
    const auto version_five=test::checkpoint_version(bytes,5),version_four=test::checkpoint_version(bytes,4);
    const auto version_three=test::checkpoint_version(bytes,3),legacy=test::checkpoint_version(bytes,1);
    require(legacy.size()==16762 && legacy[16]==3 && legacy[17]==0 && legacy[18]==0x98 && legacy[19]==0x45,
        "version-one canonical prefix changed");
    require(bytes.size()==16934 && bytes.size()<maximum_native_save_bytes && bytes[8]==6 && bytes[9]==0 &&
        bytes[20]==0xEF && bytes[27]==1,"save header is not fixed little endian");
    FrameCheckpoint decoded;std::string error;
    require(decode_checkpoint(bytes,assets,decoded,error),"valid native file rejected");
    require(encode_checkpoint(decoded,assets)==bytes,"canonical roundtrip changed bytes");
    require(decode_checkpoint(version_five,assets,decoded,error) && !decoded.overworld_exploration &&
        encode_checkpoint(decoded,assets)==bytes,"version-five save did not migrate empty overworld");
    require(decode_checkpoint(version_four,assets,decoded,error) && !decoded.maze_exploration &&
        encode_checkpoint(decoded,assets)==bytes,"version-four save did not migrate empty exploration");
    require(decode_checkpoint(version_three,assets,decoded,error) && encode_checkpoint(decoded,assets)==bytes &&
        decoded.session.scene.maze.destroyed_walls.edges().empty(),"version-three save did not migrate empty wall history");
    require(decode_checkpoint(legacy,assets,decoded,error) && encode_checkpoint(decoded,assets)==bytes,
        "version-one save did not migrate with empty enemy damage state");
    require(decoded.session.execution.completed_interrupts==state.session.execution.completed_interrupts &&
        decoded.session.scene.opening.pending_scene[3]==0xD7 &&
        decoded.session.scene.room_code_zero_action.cpu_x_after_object==0xDF &&
        decoded.session.scene.pan_zoom.camera.delta_x==99 && decoded.devices.audio_fraction==600987 &&
        decoded.devices.sound.filter.high90_input==0.125f && decoded.devices.sound.filter.low_output==-0.25f,
        "save lost nested/optional/audio fields");
    require(decoded.session.scene.audio.stack_spill==state.session.scene.audio.stack_spill,"save lost retained audio bytes");
    unsigned palette_count=0,capture_count=0;
    decoded.session.scene.encounter.palette_fade_spill.for_each_byte([&](auto address,auto byte){
        require((address==0x0460 && byte==0) || (address==0x0542 && byte==0x89),"palette spill changed");++palette_count;
    });
    decoded.session.scene.encounter.transition_capture_spill.for_each_byte([&](auto address,auto byte){
        require((address==0x0488 && byte==0x91) || (address==0x053F && byte==0),"capture spill changed");++capture_count;
    });
    require(palette_count==2 && capture_count==2,"save dropped retained zero bytes");
    const auto rejected=[&](const std::vector<std::uint8_t>& invalid,const SaveAssetIdentity& identity) {
        require(!decode_checkpoint(invalid,identity,decoded,error) && !error.empty(),"malformed save admitted");
        require(encode_checkpoint(decoded,assets)==bytes,"failed decode changed output");
    };
    for(unsigned size=0;size<36;++size)rejected({bytes.begin(),bytes.begin()+size},assets);
    for(auto size:{std::size_t(36),bytes.size()/2,bytes.size()-1})rejected({bytes.begin(),bytes.begin()+size},assets);
    auto invalid=bytes;invalid[0]^=1;rejected(invalid,assets);
    invalid=bytes;invalid[8]=7;rejected(invalid,assets);
    invalid=bytes;invalid[12]^=1;rejected(invalid,assets);
    invalid=bytes;invalid.back()^=1;rejected(invalid,assets);
    invalid=bytes;invalid[invalid.size()-172]=2;repair(invalid);rejected(invalid,assets);
    invalid=bytes;invalid.back()=2;repair(invalid);rejected(invalid,assets);
    auto different=assets;different[0]^=1;rejected(bytes,different);
    different=assets;different[1]^=1;rejected(bytes,different);
    invalid=bytes;invalid.push_back(0);repair(invalid);rejected(invalid,assets);
    invalid.resize(maximum_native_save_bytes+1);rejected(invalid,assets);
    // Fixed v1 prefix: 2 KiB CPU, 8 KiB cartridge RAM, five mapper
    // bytes, open bus, stack pointer, then interrupt-enable boolean.
    invalid=bytes;invalid[36+2048+8192+5+2]=2;repair(invalid);rejected(invalid,assets);
    invalid=bytes;invalid[36+2048+8192]=32;repair(invalid);rejected(invalid,assets);
    // The fixture's unique two-entry audio spill list, including both limits.
    const std::vector<std::uint8_t> list{2,0,0,0,0xAB,0xFF,7,0xCD};
    auto entry=std::search(bytes.begin()+36,bytes.end(),list.begin(),list.end());
    require(entry!=bytes.end(),"audio spill list missing from format");
    const auto at=static_cast<unsigned>(entry-bytes.begin());
    invalid=bytes;invalid[at+5]=0;invalid[at+6]=0;repair(invalid);rejected(invalid,assets);
    invalid=bytes;invalid[at+5]=0;invalid[at+6]=8;repair(invalid);rejected(invalid,assets);
    invalid=bytes;invalid[at]=1;invalid[at+1]=8;repair(invalid);rejected(invalid,assets);
    const std::vector<std::uint8_t> filter{0,0,0,0x3E}; // IEEE 0.125.
    const auto f=std::search(bytes.begin()+36,bytes.end(),filter.begin(),filter.end());
    require(f!=bytes.end(),"binary32 filter history missing");
    const auto filter_at=static_cast<unsigned>(f-bytes.begin());
    invalid=bytes;invalid[filter_at+2]=0xC0;invalid[filter_at+3]=0x7F;repair(invalid);rejected(invalid,assets);
    auto bad=state;bad.devices.sound.filter.low_output=std::numeric_limits<float>::quiet_NaN();
    bool threw=false;try {encode_checkpoint(bad,assets);}catch(const std::runtime_error&){threw=true;}
    require(threw,"nonfinite sound state encoded");
    // A deterministic file fixture can be checked by other implementations.
    std::filesystem::create_directories(directory);
    std::ofstream output(std::filesystem::path(directory)/"native-save-v1.bin",std::ios::binary);
    output.write(reinterpret_cast<const char*>(legacy.data()),legacy.size());
    require(bool(output),"cannot write native save fixture");
    auto combat=state;unsigned index=0;
    golgo13::decomp::visit_enemy_damage(combat.session.scene,[&](golgo13::decomp::EnemyDamageState& value){
        value={1,static_cast<std::uint8_t>(++index),static_cast<std::uint8_t>(index%63)};
    });
    require(index==47,"enemy damage schema count changed");
    const auto encoded_combat=encode_checkpoint(combat,assets);
    require(decode_checkpoint(encoded_combat,assets,decoded,error) && encode_checkpoint(decoded,assets)==encoded_combat,
        "enemy half damage state did not roundtrip");
    unsigned retained=0;golgo13::decomp::visit_enemy_damage(decoded.session.scene,[&](const golgo13::decomp::EnemyDamageState& value){retained+=value.half_damage;});
    require(retained==47,"enemy damage state dropped after load");
    const auto combat_two=test::checkpoint_version(encoded_combat,2);
    require(decode_checkpoint(combat_two,assets,decoded,error) && encode_checkpoint(decoded,assets)==encoded_combat,
        "version-two save did not migrate with empty pulse history");
    std::ofstream second(std::filesystem::path(directory)/"native-save-v2.bin",std::ios::binary);
    second.write(reinterpret_cast<const char*>(combat_two.data()),combat_two.size());require(bool(second),"cannot write v2 fixture");
    state.session.scene.audio.pulse_restart_history[0]={{{0x75,8,0xEF,0x0B}},0xAE64,6,true,true};
    const auto with_history=encode_checkpoint(state,assets);
    require(decode_checkpoint(with_history,assets,decoded,error) && decoded.session.scene.audio.pulse_restart_history==state.session.scene.audio.pulse_restart_history && encode_checkpoint(decoded,assets)==with_history,
        "pulse restart continuation history did not roundtrip");
    std::ofstream third(std::filesystem::path(directory)/"native-save-v3.bin",std::ios::binary);
    const auto sound_three=test::checkpoint_version(with_history,3);
    third.write(reinterpret_cast<const char*>(sound_three.data()),sound_three.size());require(bool(third),"cannot write v3 fixture");
    auto walls=state;const golgo13::decomp::MazeWallPose pose{0x9503,7,6,0};
    require(walls.session.scene.maze.destroyed_walls.remember(pose),"Cannot remember test wall");
    walls.session.scene.maze.painted_breach=pose;
    const auto with_walls=encode_checkpoint(walls,assets);
    require(decode_checkpoint(with_walls,assets,decoded,error) && encode_checkpoint(decoded,assets)==with_walls &&
        decoded.session.scene.maze.destroyed_walls.contains({0x9503,7,5,2}),"Physical wall progress did not roundtrip");
    require(decode_checkpoint(bytes,assets,decoded,error),"Cannot restore rejection baseline");
    for(unsigned field:{0u,1u,4u,5u,6u,7u,8u,11u,12u,13u,14u}) {
        auto broken=with_walls;broken[broken.size()-23+field]=0xff;repair(broken);rejected(broken,assets);
    }
    std::ofstream fourth(std::filesystem::path(directory)/"native-save-v4.bin",std::ios::binary);
    const auto wall_four=test::checkpoint_version(with_walls,4);
    fourth.write(reinterpret_cast<const char*>(wall_four.data()),wall_four.size());require(bool(fourth),"cannot write v4 fixture");
    auto exploration=std::make_shared<golgo::host::MazeMap>();
    exploration->observe({true,true,0x9503,8,8,7,6,0,0x74,golgo::host::MazeTrap,true});
    auto explored=walls;explored.maze_exploration=exploration;
    const auto with_map=encode_checkpoint(explored,assets);
    require(decode_checkpoint(with_map,assets,decoded,error) && decoded.maze_exploration &&
        decoded.maze_exploration->serialize()==exploration->serialize() && encode_checkpoint(decoded,assets)==with_map,
        "Maze exploration did not roundtrip with physical wall history");
    require(decode_checkpoint(bytes,assets,decoded,error),"Cannot restore map rejection baseline");
    const auto map_start=with_walls.size()-8;
    for(auto field:{0u,1u,2u,5u,6u,11u,12u,13u,14u,15u,16u,17u}) {
        auto broken=with_map;broken[map_start+field]=0xff;repair(broken);rejected(broken,assets);
    }
    auto broken=with_map;broken.back()^=1;repair(broken);rejected(broken,assets);
    broken=with_map;broken.insert(broken.end()-2,0);repair(broken);rejected(broken,assets);
    std::ofstream fifth(std::filesystem::path(directory)/"native-save-v5.bin",std::ios::binary);
    const auto maze_five=test::checkpoint_version(with_map,5);
    fifth.write(reinterpret_cast<const char*>(maze_five.data()),maze_five.size());require(bool(fifth),"cannot write v5 fixture");
    auto world=std::make_shared<golgo::host::OverworldMap>();
    world->observe({golgo::host::MapMode::Ground,1,1,2048,1025});
    auto with_world=explored;with_world.overworld_exploration=world;
    const auto world_file=encode_checkpoint(with_world,assets);
    require(decode_checkpoint(world_file,assets,decoded,error) && decoded.overworld_exploration &&
        decoded.overworld_exploration->serialize()==world->serialize() && encode_checkpoint(decoded,assets)==world_file,
        "Overworld graph/pose did not roundtrip with maze history");
    require(decode_checkpoint(bytes,assets,decoded,error),"Cannot restore overworld rejection baseline");
    const auto world_start=with_map.size()-4;
    for(unsigned field:{0u,1u,2u,5u,6u,7u,8u,9u,10u,11u,13u,14u,15u,16u,17u,19u,21u,23u}) {
        auto malformed=world_file;malformed[world_start+field]=0xff;repair(malformed);rejected(malformed,assets);
    }
    auto malformed=world_file;malformed.back()^=1;repair(malformed);rejected(malformed,assets);
    std::ofstream sixth(std::filesystem::path(directory)/"native-save-v6.bin",std::ios::binary);
    sixth.write(reinterpret_cast<const char*>(world_file.data()),world_file.size());require(bool(sixth),"Cannot write V6 fixture");
    std::cout<<"Native save bytes="<<bytes.size()<<" header=36; roundtrip, sparse state, rejection and transactional decode passed\n";
}
}
int main(int argc,char** argv) {
    try {require(argc==2,"expected fixture directory");checks(argv[1]);}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
