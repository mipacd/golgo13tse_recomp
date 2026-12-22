#include <kos.h>
#include <dc/vmu_pkg.h>
#include <dc/maple/purupuru.h>
#include "console_model.hpp"
#include "input_host.hpp"
#include "native_probe.hpp"
#include "checkpoint_codec.hpp"
#include "gameplay_settings.hpp"
#include <algorithm>
#include <limits>
#include <dirent.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

extern "C" {extern volatile NativeConsoleProbe golgo_native_console_probe;}
namespace golgo13::dreamcast {
using namespace native;
namespace {
maple_device_t* rumble_pack() {
    for(unsigned unit=1;unit<=2;++unit) {
        auto* device=maple_enum_dev(0,unit);
        if(device && (device->info.functions&MAPLE_FUNC_PURUPURU))return device;
    }
    return nullptr;
}
constexpr const char* application="GOLGO13_NATIVE";
unsigned bit(unsigned mask) {unsigned i=0;while((mask>>i)!=1)++i;return i;}
const char* path(unsigned unit) {return unit==1 ? "/vmu/a1/G13NATIVEINP" : "/vmu/a2/G13NATIVEINP";}
bool memory_card(unsigned unit) {
    const auto* device=maple_enum_dev(0,unit);return device && (device->info.functions&MAPLE_FUNC_MEMCARD);
}
std::string save_path(unsigned unit,unsigned slot,unsigned copy) {
    char name[48];std::snprintf(name,sizeof(name),"/vmu/a%u/G13NSV%02u%c",unit,slot,copy ? 'B' : 'A');return name;
}
struct SavedCopy {
    unsigned unit=0,copy=0;std::uint64_t generation=0;
    std::vector<std::uint8_t> data;
};
bool read_copy(unsigned unit,unsigned slot,unsigned copy,SavedCopy& result) {
    const auto name=save_path(unit,slot,copy);const auto file=fs_open(name.c_str(),O_RDONLY|O_META);
    if(file<0)return false;
    const auto size=fs_total(file);
    if(size<128 || size>static_cast<ssize_t>(maximum_native_save_bytes+4096)){fs_close(file);return false;}
    std::vector<std::uint8_t> bytes(static_cast<unsigned>(size));
    const bool read=fs_read(file,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size());fs_close(file);
    vmu_pkg_t package{};
    if(!read || vmu_pkg_parse(bytes.data(),bytes.size(),&package)!=0 || std::strncmp(package.app_id,application,16)!=0 ||
        package.data_len<48 || static_cast<std::size_t>(package.data_len)>maximum_native_save_bytes+12 ||
        std::memcmp(package.data,"G13G",4)!=0)return false;
    std::uint64_t generation=0;
    for(unsigned i=0;i<8;++i)generation|=std::uint64_t(package.data[4+i])<<(8*i);
    if(!generation)return false;
    result={unit,copy,generation,{package.data+12,package.data+package.data_len}};return true;
}
std::vector<SavedCopy> saved_copies(unsigned slot) {
    std::vector<SavedCopy> copies;
    for(unsigned unit=1;unit<=2;++unit)if(memory_card(unit))for(unsigned copy=0;copy<2;++copy) {
        SavedCopy value;if(read_copy(unit,slot,copy,value))copies.push_back(std::move(value));
    }
    std::stable_sort(copies.begin(),copies.end(),[](const SavedCopy& a,const SavedCopy& b){return a.generation>b.generation;});
    return copies;
}
}
bool InputHost::game_saves_available() const {return game_ && (memory_card(1) || memory_card(2));}
void InputHost::refresh_saves() {
    slot_cache_.fill(false);
    for(unsigned unit=1;unit<=2;++unit)if(memory_card(unit)) {
        const auto folder=std::string("/vmu/a")+std::to_string(unit);
        auto* directory=opendir(folder.c_str());if(!directory)continue;
        while(const auto* entry=readdir(directory)) {
            const auto* name=entry->d_name;
            if(std::strlen(name)!=9 || std::strncmp(name,"G13NSV",6)!=0 ||
                name[6]<'0' || name[6]>'9' || name[7]<'0' || name[7]>'9' ||
                (name[8]!='A' && name[8]!='B'))continue;
            const unsigned slot=(name[6]-'0')*10+(name[7]-'0');if(slot<=50)slot_cache_[slot]=true;
        }
        closedir(directory);
    }
}
bool InputHost::game_slot_exists(unsigned slot) const {
    if(slot>50 || !game_saves_available())return false;
    return slot_cache_[slot];
}
bool InputHost::save_game(unsigned slot,std::string& error) {
    stop_feedback();
    error.clear();if(slot>50 || !game_){error="INVALID GAME SLOT";return false;}
    if(!game_saves_available()){error="INSERT VMU IN PORT A";return false;}
    std::vector<std::uint8_t> save;if(!game_->export_save(save,error))return false;
    if(before_save_)before_save_(save_context_);
    const auto copies=saved_copies(slot);
    const unsigned unit=copies.empty() ? (memory_card(1) ? 1 : 2) : copies.front().unit;
    const unsigned target=copies.empty() ? 0 : 1-copies.front().copy;
    if(!copies.empty() && copies.front().generation==std::numeric_limits<std::uint64_t>::max()){error="SAVE GENERATION EXHAUSTED";return false;}
    const auto generation=copies.empty() ? 1 : copies.front().generation+1;
    std::vector<std::uint8_t> payload{'G','1','3','G'};
    for(unsigned i=0;i<8;++i)payload.push_back(static_cast<std::uint8_t>(generation>>(8*i)));
    payload.insert(payload.end(),save.begin(),save.end());
    vmu_pkg_t package{};std::strcpy(package.app_id,application);
    std::snprintf(package.desc_short,sizeof(package.desc_short),"GOLGO SAVE %02u",slot);
    std::strcpy(package.desc_long,"GOLGO 13 NATIVE GAME SAVE");package.eyecatch_type=VMUPKG_EC_NONE;
    package.data_len=payload.size();package.data=payload.data();std::uint8_t* bytes=nullptr;int size=0;
    if(vmu_pkg_build(&package,&bytes,&size)<0){error="CANNOT PACKAGE GAME SAVE";return false;}
    const auto name=save_path(unit,slot,target);const auto file=fs_open(name.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_META);
    bool good=false;
    if(file>=0){good=fs_write(file,bytes,size)==size;if(fs_close(file)!=0)good=false;}
    std::free(bytes);
    SavedCopy verified;
    if(!good || !read_copy(unit,slot,target,verified) || verified.generation!=generation || verified.data!=save) {
        error="VMU SAVE FAILED / CHECK FREE BLOCKS";refresh_saves();return false;
    }
    slot_cache_[slot]=1;++golgo_native_console_probe.game_saves;
    if(slot==0)++golgo_native_console_probe.autosaves;
    golgo_native_console_probe.save_bytes=save.size();return true;
}
bool InputHost::load_game(unsigned slot,std::string& error) {
    stop_feedback();
    error.clear();if(slot>50 || !game_){error="INVALID GAME SLOT";return false;}
    if(!game_saves_available()){error="INSERT VMU IN PORT A";return false;}
    const auto copies=saved_copies(slot);
    for(const auto& copy:copies)if(game_->import_save(copy.data,error)) {
        game_loaded_=true;++golgo_native_console_probe.game_loads;slot_cache_[slot]=1;
        golgo_native_console_probe.updates=game_->session().execution().completed_interrupts;
        const auto& ram=game_->memory().cpu_ram;
        golgo_native_console_probe.route=ram[0xFB];golgo_native_console_probe.phase=ram[0x14];golgo_native_console_probe.room=ram[0x17];
        return true;
    }
    if(copies.empty())error="NO VALID VMU SAVE";
    return false;
}
bool InputHost::start_game_act(unsigned index,std::string& error) {
    stop_feedback();
    if(!game_){error="GAME NOT ATTACHED";return false;}
    if(!game_->start_act(index,error))return false;
    if(before_save_)before_save_(save_context_);
    game_loaded_=true;
    ++golgo_native_console_probe.act_starts;golgo_native_console_probe.selected_act=index+1;
    golgo_native_console_probe.updates=game_->session().execution().completed_interrupts;
    const auto& ram=game_->memory().cpu_ram;
    golgo_native_console_probe.route=ram[0xFB];golgo_native_console_probe.phase=ram[0x14];golgo_native_console_probe.room=ram[0x17];
    return true;
}
bool InputHost::start_game_maze(golgo::host::MazeSelection selection,std::string& error) {
    stop_feedback();if(!game_){error="GAME NOT ATTACHED";return false;}
    if(!game_->start_maze_run(selection,error))return false;
    if(before_save_)before_save_(save_context_);
    game_loaded_=true;++golgo_native_console_probe.maze_run_starts;
    golgo_native_console_probe.updates=game_->session().execution().completed_interrupts;
    const auto& ram=game_->memory().cpu_ram;golgo_native_console_probe.route=ram[0xfb];
    golgo_native_console_probe.phase=ram[0x14];golgo_native_console_probe.room=ram[0x17];return true;
}
void InputHost::end_game_maze() {
    stop_feedback();if(game_)game_->reset();
    if(before_save_)before_save_(save_context_);
    game_loaded_=true;++golgo_native_console_probe.manual_resets;
}
InputProfile default_input_profile() {
    InputProfile profile;
    constexpr unsigned buttons[]{CONT_A,CONT_X,CONT_Y,CONT_START,CONT_DPAD_UP,CONT_DPAD_DOWN,CONT_DPAD_LEFT,CONT_DPAD_RIGHT};
    for(unsigned i=0;i<8;++i)profile.controller[i]={BindingKind::Button,static_cast<std::uint16_t>(bit(buttons[i]))};
    profile.controller[8]={BindingKind::AxisPositive,0};profile.controller[9]={BindingKind::AxisPositive,1};
    profile.controller[10]={BindingKind::Button,static_cast<std::uint16_t>(bit(CONT_B))};
    return profile;
}
PhysicalInput physical_input(const cont_state_t* state) {
    PhysicalInput input;input.connected=state!=nullptr;
    if(!state)return input;
    for(unsigned i=0;i<input.buttons.size();++i)input.buttons[i]=(state->buttons&(1u<<i))!=0;
    input.axes[0]=state->ltrig*128;input.axes[1]=state->rtrig*128;
    input.axes[2]=state->joyx*256;input.axes[3]=state->joyy*256;return input;
}
unsigned menu_navigation(const cont_state_t* state) {
    if(!state)return 0;
    unsigned controls=0;const auto b=state->buttons;
    if((b&CONT_DPAD_UP) || state->joyy<-32)controls|=NavUp;
    if((b&CONT_DPAD_DOWN) || state->joyy>32)controls|=NavDown;
    if((b&CONT_DPAD_LEFT) || state->joyx<-32)controls|=NavLeft;
    if((b&CONT_DPAD_RIGHT) || state->joyx>32)controls|=NavRight;
    if(b&CONT_A)controls|=NavAccept;
    if(b&CONT_B)controls|=NavBack;
    if((b&(CONT_START|CONT_Y))==(CONT_START|CONT_Y))controls|=CancelCapture;
    if((b&(CONT_B|CONT_Y))==(CONT_B|CONT_Y))controls|=ClearCapture;
    return controls;
}
std::string InputHost::binding_name(InputBinding binding) const {
    if(binding.kind==BindingKind::None)return "UNBOUND";
    if(binding.kind==BindingKind::AxisPositive || binding.kind==BindingKind::AxisNegative) {
        const char* names[]{"LEFT TRIGGER","RIGHT TRIGGER","STICK HORIZONTAL","STICK VERTICAL"};
        return std::string(binding.code<4 ? names[binding.code] : "AXIS")+(binding.kind==BindingKind::AxisPositive ? " +" : " -");
    }
    if(binding.kind!=BindingKind::Button || binding.code>=32)return "UNBOUND";
    const auto mask=1u<<binding.code;
    if(mask==CONT_A)return "A";
    if(mask==CONT_B)return "B";
    if(mask==CONT_X)return "X";
    if(mask==CONT_Y)return "Y";
    if(mask==CONT_START)return "START";
    if(mask==CONT_DPAD_UP)return "DPAD UP";
    if(mask==CONT_DPAD_DOWN)return "DPAD DOWN";
    if(mask==CONT_DPAD_LEFT)return "DPAD LEFT";
    if(mask==CONT_DPAD_RIGHT)return "DPAD RIGHT";
    return "BUTTON "+std::to_string(binding.code+1);
}
bool InputHost::set_decensor(bool enabled,std::string& error) {
    if(!game_){error="GAME NOT ATTACHED";return false;}
    const bool before=game_->decensor_enabled();
    if(!game_->set_decensor(enabled,error))return false;
    decensor_=enabled;content_changed_|=before!=enabled;return true;
}
bool InputHost::save_input(const InputProfile& profile,std::string& error) {
    return save_preferences({profile,autosave_,decensor_,cheats_,difficulty_,feedback_output_.enabled(),audio_channels_,game_ && game_->maze_turn_audio(),game_ && game_->health_bar_enabled(),!game_ || game_->remember_maze_walls(),maze_map_,overworld_map_,!game_ || game_->screen_fill_enabled(),golgo::host::FrameRate::Default,display_,maze_3d_,golgo::host::MazeRenderResolution::Standard480,aspect_},error);
}
bool InputHost::set_maze_turn_audio(bool enabled,std::string& error) {
    if(!game_ || !game_->configure_maze_turn_audio(enabled)){error="NATIVE UPDATE IN PROGRESS";return false;}
    return true;
}
bool InputHost::set_audio_channels(golgo::host::AudioChannels channels,std::string& error) {
    if(!audio_configure_ || static_cast<unsigned>(channels)>1){error="AICA SUPPORTS MONO / STEREO";return false;}
    if(!audio_configure_(audio_context_,channels,error))return false;
    audio_channels_=channels;return true;
}
bool InputHost::set_cheats(const golgo::host::CheatSettings& settings,std::string& error) {
    if(!game_ || !valid_cheats(settings) || !game_->configure_gameplay_rules(gameplay_rules_for(settings,challenge_active(),difficulty_))){error="GAMEPLAY SETTINGS REJECTED";return false;}
    cheats_=settings;return true;
}
bool InputHost::set_difficulty(golgo::host::Difficulty mode,std::string& error) {
    if(!game_ || static_cast<unsigned>(mode)>2){error="INVALID DIFFICULTY";return false;}
    auto rules=game_->gameplay_rules();rules.difficulty=static_cast<decomp::Difficulty>(mode);
    if(!game_->configure_gameplay_rules(rules)){error="NATIVE UPDATE IN PROGRESS";return false;}
    difficulty_=mode;return true;
}
bool InputHost::save_preferences(const NativeSettings& settings,std::string& error) {
    stop_feedback();
    profile_checked_=true; // Never replace the user's live edits on later attachment.
    unsigned unit=1;while(unit<=2 && !memory_card(unit))++unit;
    if(unit>2){error="INSERT VMU IN PORT A";return false;}
    std::ostringstream stream;if(!write_native_settings(stream,"DREAMCAST",settings)){error="INVALID SETTINGS";return false;}
    const auto text=stream.str();vmu_pkg_t package{};
    std::strcpy(package.desc_short,"GOLGO 13 INPUT");std::strcpy(package.desc_long,"GOLGO 13 NATIVE INPUT SETTINGS");
    std::strcpy(package.app_id,application);package.eyecatch_type=VMUPKG_EC_NONE;
    package.data_len=text.size();package.data=reinterpret_cast<const std::uint8_t*>(text.data());
    std::uint8_t* bytes=nullptr;int size=0;
    if(vmu_pkg_build(&package,&bytes,&size)<0){error="CANNOT PACKAGE SETTINGS";return false;}
    // We own the VMS header/CRC. O_META bypasses VMUFS's automatic wrapping.
    const auto file=fs_open(path(unit),O_WRONLY|O_CREAT|O_TRUNC|O_META);bool good=false;
    if(file>=0) {
        good=fs_write(file,bytes,size)==size;
        if(fs_close(file)!=0)good=false;
    }
    std::free(bytes);
    if(!good){error="VMU WRITE FAILED";return false;}
    autosave_=settings.autosave;maze_map_=settings.maze_map;overworld_map_=settings.overworld_map;++golgo_native_console_probe.input_saves;return true;
}
bool InputHost::load_settings(NativeSettings& settings) {
    if(profile_checked_ || (!memory_card(1) && !memory_card(2)))return false;
    profile_checked_=true;
    for(unsigned unit=1;unit<=2;++unit) {
        if(!memory_card(unit))continue;
        // Ordinary fopen strips the VMS header automatically, so parsing it
        // again would reject a valid profile. Read the complete package raw.
        const auto file=fs_open(path(unit),O_RDONLY|O_META);if(file<0)continue;
        const auto size=fs_total(file);
        if(size<128 || size>16384){fs_close(file);continue;}
        std::vector<std::uint8_t> bytes(static_cast<unsigned>(size));
        const bool read=fs_read(file,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size());fs_close(file);
        vmu_pkg_t package{};
        if(!read || vmu_pkg_parse(bytes.data(),bytes.size(),&package)!=0 ||
           std::strncmp(package.app_id,application,16)!=0 || package.data_len<=0 || package.data_len>8192)continue;
        std::istringstream stream(std::string(reinterpret_cast<const char*>(package.data),package.data_len));
        std::string error;NativeSettings restored;
        if(read_native_settings(stream,"DREAMCAST",restored,error) && restored.input.controller[8].kind!=BindingKind::None &&
           restored.input.devices!=InputDevices::Keyboard){settings=restored;autosave_=restored.autosave;maze_map_=restored.maze_map;overworld_map_=restored.overworld_map;
            ++golgo_native_console_probe.input_loads;return true;}
    }
    return false;
}
bool InputHost::vibration_available() const {return rumble_pack()!=nullptr;}
InputHost::~InputHost() {
    stop_feedback();
    // A continuous motor needs its stop packet even when another Maple
    // transaction was busy during shutdown. Keep retries bounded.
    for(unsigned attempt=0;attempt<32 && feedback_command_;++attempt){thd_sleep(1);output_feedback(true);}
}
void InputHost::set_vibration(bool enabled) {feedback_output_.enabled(enabled);output_feedback(false);}
void InputHost::feedback(const decomp::GameplayEvents& events) {
    for(unsigned i=0;i<events.counts.size();++i)golgo_native_console_probe.gameplay_events[i]+=events.counts[i];
    feedback_output_.submit(events);
}
void InputHost::output_feedback(bool blocked) {
    auto* device=rumble_pack();
    golgo_native_console_probe.vibration_enabled=feedback_output_.enabled();
    const auto next=feedback_output_.poll(timer_ms_gettime64(),device!=nullptr,blocked);
    if(next)feedback_command_=next;
    if(!device){feedback_command_.reset();return;}
    if(feedback_command_ && purupuru_rumble_raw(device,golgo::dreamcast::rumble_command(*feedback_command_))==MAPLE_EOK) {
        if(feedback_command_->milliseconds)++golgo_native_console_probe.vibration_commands;
        else ++golgo_native_console_probe.vibration_stops;
        feedback_command_.reset();
    }
}
void InputHost::stop_feedback() {
    if(feedback_output_.cancel() || feedback_command_)feedback_command_=golgo::host::FeedbackPulse{};
    output_feedback(true); // Retry a busy Maple stop on later host polls.
}
} // namespace golgo13::dreamcast
