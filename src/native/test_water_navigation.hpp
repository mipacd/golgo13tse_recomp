#pragma once

// Test-only steering through immutable underwater terrain. This planner never
// changes game state; the real collision gate accepts/rejects each NES input.
#include "native_memory_bus.hpp"
#include "scene_controller.hpp"
#include <array>
#include <queue>
#include <stdexcept>
#include <vector>

namespace golgo13::native::test {
class WaterNavigation {
public:
    struct Exit {std::uint8_t column,y,extent;};
    explicit WaterNavigation(const decomp::NativeCartridgeImage& image):image_(image){}
    void suspend() noexcept {room_=256;moving_=false;}

    std::uint8_t input(const decomp::SceneController& scene,Exit exit,unsigned tick){
        const auto& room=scene.rooms().state();const auto& player=scene.sprites().state().sprites[0];
        if(room_!=room.active_room){build(scene);moving_=false;}
        const int x=room.coarse_scroll*256+room.fine_scroll+player.x,y=player.y;
        if(room.palette_hold || y>224)return 0;
        if(moving_){
            const int remaining=direction_==0x80 ? target_x_-x : direction_==0x40 ? x-target_x_ :
                direction_==0x20 ? target_y_-y : y-target_y_;
            if(remaining>0)return remaining==1 ? 0 : direction_;
            moving_=false;
        }
        // Input is polled for the next update. Stopping one pixel before a
        // waypoint lets the preceding command arrive exactly at the grid node.
        if(x%8){begin(x,y,x+(x%8<4 ? -x%8 : 8-x%8),y);return direction_;}
        if(y%8){begin(x,y,x,y+(y%8<4 ? -y%8 : 8-y%8));return direction_;}
        if(inside(exit,x,y))return (exit.y&0x80) ? 0x10 : 0;
        const unsigned columns=width_/8;
        if(x<0 || x>=int(width_))throw std::runtime_error("Underwater pilot left decoded room extent");
        const unsigned start=(y/8)*columns+x/8;
        std::vector<int> first(columns*29,-1);std::queue<unsigned> pending;
        first[start]=0;pending.push(start);
        constexpr std::array<unsigned,4> buttons{0x80,0x20,0x10,0x40};
        constexpr std::array<int,4> dx{8,0,0,-8},dy{0,8,-8,0};
        while(!pending.empty()){
            const unsigned at=pending.front();pending.pop();
            const int from_x=(at%columns)*8,from_y=(at/columns)*8;
            if(at!=start && inside(exit,from_x,from_y)){
                const unsigned direction=first[at];
                begin(x,y,x+(direction==0x80 ? 8 : direction==0x40 ? -8 : 0),
                    y+(direction==0x20 ? 8 : direction==0x10 ? -8 : 0));
                return static_cast<std::uint8_t>(direction_|(tick%12==0 ? 1 : 0));
            }
            for(unsigned i=0;i<4;++i){
                const int nx=from_x+dx[i],ny=from_y+dy[i];
                if(nx<0 || nx>=int(width_) || ny<0 || ny>224)continue;
                const unsigned next=(ny/8)*columns+nx/8;
                if(first[next]!=-1 || !allows(from_x,from_y,buttons[i],room.vertical_scroll))continue;
                first[next]=at==start ? int(buttons[i]) : first[at];pending.push(next);
            }
        }
        throw std::runtime_error("No decoded underwater passage to selected room exit");
    }
private:
    const decomp::NativeCartridgeImage& image_;
    unsigned room_=256,width_=0;
    std::vector<std::uint8_t> tiles_;
    int target_x_=0,target_y_=0;
    std::uint8_t direction_=0;
    bool moving_=false;

    static bool inside(Exit exit,int x,int y){
        const unsigned column=x/16,top=static_cast<std::uint8_t>(exit.y<<4);
        return column>=exit.column && column<=static_cast<std::uint8_t>(exit.column+(exit.extent&15)) &&
            y>=int(top) && y<=int(static_cast<std::uint8_t>(top+(exit.extent&0xf0)));
    }
    void begin(int x,int y,int tx,int ty){
        target_x_=tx;target_y_=ty;direction_=tx>x ? 0x80 : tx<x ? 0x40 : ty>y ? 0x20 : 0x10;moving_=true;
    }
    void build(const decomp::SceneController& scene){
        const auto& room=scene.rooms().state();const auto* definition=image_.rooms().room(room.active_room);
        if(!definition)throw std::runtime_error("Unknown underwater room definition");
        room_=room.active_room;width_=definition->record.parameter_words*256u;
        tiles_.assign(width_/8*30,0xff);
        for(unsigned col=0;col<width_/16;++col){
            const auto column=image_.room_tiles().column(room.parameters,definition->record.parameter_words,
                room.palette_option_high,room.palette_option_low,col);
            if(!column)throw std::runtime_error("Incomplete underwater graphics data");
            for(unsigned row=0;row<30;++row){tiles_[row*(width_/8)+col*2]=column->left[row];tiles_[row*(width_/8)+col*2+1]=column->right[row];}
        }
    }
    bool allows(int x,int y,unsigned direction,unsigned scroll_y) const{
        // At an aligned node, $F333 starts with X=3/Y=0 and replaces only
        // the moving axis. $F6BC/$F6EB then rejects tile indices $60 and up.
        const int sample_x=x+(direction==0x80 ? 16 : direction==0x40 ? -8 : 3);
        const unsigned sample_y=static_cast<std::uint8_t>(y+(direction==0x10 ? -8 : direction==0x20 ? 16 : 0)+scroll_y);
        return sample_x>=0 && sample_x<int(width_) && sample_y<240 && tiles_[(sample_y/8)*(width_/8)+sample_x/8]<0x60;
    }
};
}
