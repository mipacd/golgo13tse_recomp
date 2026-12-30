#include "settings_profile.hpp"
#include "gameplay_settings.hpp"
#include <sstream>
#include <iomanip>

namespace golgo13::native {
bool write_native_settings(std::ostream& output,const std::string& platform,const NativeSettings& settings) {
    if(static_cast<unsigned>(settings.aspect)>2)return false;
    if(static_cast<unsigned>(settings.audio_rendering)>2)return false;
    if(!valid_shader_selection(settings.shaders))return false;
    if(static_cast<unsigned>(settings.autosave)>2 || !valid_cheats(settings.cheats) || static_cast<unsigned>(settings.difficulty)>2 || static_cast<unsigned>(settings.audio_channels)>3 || static_cast<unsigned>(settings.maze_map)>2 || static_cast<unsigned>(settings.framerate)>1 || static_cast<unsigned>(settings.window_mode)>2 || static_cast<unsigned>(settings.maze_resolution)>3)return false;
    std::ostringstream input;
    if(!write_input_profile(input,platform,settings.input))return false;
    output<<"GOLGO_NATIVE_SETTINGS 19 "<<platform<<'\n'<<"autosave "<<unsigned(settings.autosave)
          <<'\n'<<"decensor "<<unsigned(settings.decensor)<<'\n'
          <<"cheats "<<unsigned(settings.cheats.health)<<' '<<unsigned(settings.cheats.bullets)<<' '
          <<unsigned(settings.cheats.disable_passive_health_loss)<<'\n'<<"difficulty "<<unsigned(settings.difficulty)<<'\n'
          <<"vibration "<<unsigned(settings.vibration)<<'\n'<<"audio_channels "<<unsigned(settings.audio_channels)<<'\n'
          <<"maze_turn_audio "<<unsigned(settings.maze_turn_audio)<<'\n'
          <<"health_bar "<<unsigned(settings.health_bar)<<'\n'
          <<"remember_maze_walls "<<unsigned(settings.remember_maze_walls)<<'\n'
          <<"maze_map "<<unsigned(settings.maze_map)<<'\n'
          <<"overworld_map "<<unsigned(settings.overworld_map)<<'\n'
          <<"screen_fill "<<unsigned(settings.screen_fill)<<'\n'
          <<"framerate "<<unsigned(settings.framerate)<<'\n'
          <<"window_mode "<<unsigned(settings.window_mode)<<'\n'
          <<"maze_render "<<unsigned(settings.maze_3d)<<' '<<unsigned(settings.maze_resolution)<<'\n'
          <<"aspect "<<unsigned(settings.aspect)<<'\n'
          <<"audio_rendering "<<unsigned(settings.audio_rendering)<<'\n'
          <<"shader_chain "<<settings.shaders.size()<<'\n';
    for(const auto& shader:settings.shaders)output<<"shader "<<std::quoted(shader)<<'\n';
    output<<"vsync "<<unsigned(settings.vsync)<<'\n';
    output<<input.str();
    return bool(output);
}
bool read_native_settings(std::istream& input,const std::string& platform,NativeSettings& output,std::string& error) {
    error.clear();std::string text;char byte;
    while(input.get(byte)) {
        if(text.size()==8192){error="SETTINGS TOO LARGE";return false;}
        text.push_back(byte);
    }
    if(input.bad()){error="CANNOT READ SETTINGS";return false;}
    std::istringstream stream(text);std::string magic,tag,key;unsigned version=0,mode=0;
    if(!(stream>>magic>>version>>tag)){error="INVALID SETTINGS HEADER";return false;}
    NativeSettings next;
    if(magic=="GOLGO_NATIVE_INPUT") {
        std::istringstream legacy(text);
        if(!read_input_profile(legacy,platform,next.input,error))return false;
    } else {
        if(magic!="GOLGO_NATIVE_SETTINGS" || version<1 || version>19 || tag!=platform ||
           !(stream>>key>>mode) || key!="autosave" || mode>2){error="INVALID SETTINGS HEADER";return false;}
        next.autosave=static_cast<golgo::host::AutosaveMode>(mode);
        if(version>=2) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="decensor" || value>1){error="INVALID CONTENT SETTINGS";return false;}
            next.decensor=value!=0;
        }
        if(version>=3) {
            unsigned health=0,ammunition=0,passive=0;
            if(!(stream>>key>>health>>ammunition>>passive) || key!="cheats" || health>2 || ammunition>2 || passive>1){
                error="INVALID GAMEPLAY SETTINGS";return false;
            }
            next.cheats={static_cast<golgo::host::CounterCheat>(health),static_cast<golgo::host::CounterCheat>(ammunition),passive!=0};
        }
        if(version>=4) {
            unsigned difficulty=0;
            if(!(stream>>key>>difficulty) || key!="difficulty" || difficulty>2){error="INVALID DIFFICULTY";return false;}
            next.difficulty=static_cast<golgo::host::Difficulty>(difficulty);
        }
        if(version>=5) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="vibration" || value>1){error="INVALID VIBRATION SETTING";return false;}
            next.vibration=value!=0;
        }
        if(version>=6) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="audio_channels" || value>3){error="INVALID AUDIO CHANNEL SETTING";return false;}
            next.audio_channels=static_cast<golgo::host::AudioChannels>(value);
        }
        if(version>=7) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="maze_turn_audio" || value>1){error="INVALID MAZE AUDIO SETTING";return false;}
            next.maze_turn_audio=value!=0;
        }
        if(version>=8) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="health_bar" || value>1){error="INVALID HEALTH BAR SETTING";return false;}
            next.health_bar=value!=0;
        }
        if(version>=9) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="remember_maze_walls" || value>1){error="INVALID MAZE WALL SETTING";return false;}
            next.remember_maze_walls=value!=0;
        }
        if(version>=10) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="maze_map" || value>2){error="INVALID MAZE MAP SETTING";return false;}
            next.maze_map=static_cast<golgo::host::MazeMapDisplay>(value);
        }
        if(version>=11) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="overworld_map" || value>1){error="INVALID OVERWORLD MAP SETTING";return false;}
            next.overworld_map=value!=0;
        }
        if(version>=12) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="screen_fill" || value>1){error="INVALID SCREEN FILL SETTING";return false;}
            next.screen_fill=value!=0;
        }
        if(version>=13) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="framerate" || value>1){error="INVALID FRAMERATE SETTING";return false;}
            next.framerate=static_cast<golgo::host::FrameRate>(value);
        }
        if(version>=14) {
            unsigned value=0;
            if(!(stream>>key>>value) || key!="window_mode" || value>2){error="INVALID WINDOW MODE";return false;}
            next.window_mode=static_cast<golgo::host::DisplayMode>(value);
        }
        if(version>=15){
            unsigned enabled=0,resolution=0;
            if(!(stream>>key>>enabled>>resolution) || key!="maze_render" || enabled>1 || resolution>3){error="INVALID MAZE RENDER SETTING";return false;}
            next.maze_3d=enabled!=0;next.maze_resolution=static_cast<golgo::host::MazeRenderResolution>(resolution);
        }
        if(version>=16){
            unsigned aspect=0;
            if(!(stream>>key>>aspect) || key!="aspect" || aspect>2){error="INVALID ASPECT SETTING";return false;}
            next.aspect=static_cast<golgo::host::AspectRatio>(aspect);
        }
        if(version>=17){
            unsigned rendering=0;
            if(!(stream>>key>>rendering) || key!="audio_rendering" || rendering>2){error="INVALID AUDIO RENDERING SETTING";return false;}
            next.audio_rendering=static_cast<golgo::host::AudioRendering>(rendering);
        }
        if(version>=18){
            unsigned count=0;
            if(!(stream>>key>>count) || key!="shader_chain" || count>16){error="INVALID SHADER CHAIN";return false;}
            for(unsigned i=0;i<count;++i){std::string path;
                if(!(stream>>key>>std::quoted(path)) || key!="shader"){error="INVALID SHADER SELECTION";return false;}
                next.shaders.push_back(std::move(path));
            }
            if(!valid_shader_selection(next.shaders)){error="INVALID SHADER SELECTION";return false;}
        }
        if(version>=19){
            unsigned value=0;
            if(!(stream>>key>>value) || key!="vsync" || value>1){error="INVALID VSYNC SETTING";return false;}
            next.vsync=value!=0;
        }else next.vsync=next.framerate==golgo::host::FrameRate::MatchRefresh;
        if(!read_input_profile(stream,platform,next.input,error))return false;
    }
    output=next;return true;
}
} // namespace golgo13::native
