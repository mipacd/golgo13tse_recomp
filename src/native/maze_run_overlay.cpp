#include "maze_run_overlay.hpp"
#include "ui_font.hpp"
#include <algorithm>

namespace golgo13::native {
void MazeRunOverlay::text(unsigned x,unsigned y,const std::string& value,std::uint32_t color,unsigned scale) {
    for(char c:value) {
        const auto* rows=ui_glyph(c);
        for(unsigned row=0;row<7;++row)for(unsigned col=0;col<5;) {
            if(!(rows[row]&(16>>col))){++col;continue;}
            const auto begin=col;while(col<5 && (rows[row]&(16>>col)))++col;
            const auto px=x+begin*scale,py=y+row*scale;
            if(px<256 && py<240)rectangles_.push_back({px,py,std::min((col-begin)*scale,256-px),std::min(scale,240-py),color});
        }
        x+=6*scale;
    }
}
void MazeRunOverlay::update(const FrameRuntime& game,bool map_open) {
    rectangles_.clear();const auto* selection=game.maze_run_selection();if(!selection)return;
    const auto& progress=game.maze_run_progress();
    if(progress.finished) {
        rectangles_.push_back({0,0,256,240,0xff101a27});
        const auto centered=[&](unsigned y,const std::string& value,std::uint32_t color,unsigned scale=1){
            text((256-std::min(256u,static_cast<unsigned>(value.size())*6*scale))/2,y,value,color,scale);
        };
        centered(28,progress.won ? "MAZE COMPLETE" : "RUN ENDED",0xff88e6dd,2);
        centered(70,golgo::host::maze_time(progress.frames),0xfff3f6f9,2);
        centered(104,selection->challenge ? "CHALLENGE ON" : "CHALLENGE OFF",0xfff3f6f9);
        centered(128,golgo::host::maze_password(*selection),0xffffde79,2);
        centered(184,"OPEN THE REMASTER MENU",0xff88e6dd);
        centered(200,"CHOOSE A MAZE OR RETURN TO TITLE",0xfff3f6f9);
    } else if(map_open) {
        // Replace the ordinary map's one-line footer with two separate rows.
        rectangles_.push_back({0,220,256,20,0xff101a27});
        text(8,220,"MAP OR BACK TO CLOSE",0xff88e6dd);
        text(74,230,"PASSWORD "+golgo::host::maze_password(*selection),0xffffde79);
        if(const auto* generated=game.generated_maze()) {
            const auto selector=game.session().scene().maze().state().selector;
            if(selector<generated->definition().floors.size()) {
                const auto& floor=generated->definition().floors[selector];
                text(196,8,std::to_string(floor.level+1)+"F-"+char('A'+floor.segment),0xfff3f6f9);
            }
        }
    } else text(104,232,golgo::host::maze_time(progress.frames),0xfff3f6f9);
}
void MazeRunOverlay::paint(std::array<std::uint32_t,256*240>& pixels) const noexcept {
    for(const auto& rect:rectangles_)for(unsigned row=rect.y;row<rect.y+rect.height;++row)
        std::fill_n(pixels.begin()+row*256+rect.x,rect.width,rect.color);
}
}
