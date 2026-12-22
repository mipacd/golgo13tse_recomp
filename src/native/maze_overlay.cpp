#include "maze_overlay.hpp"
#include "ui_font.hpp"
#include <algorithm>
#include <cstdlib>
#include <utility>
namespace golgo13::native {
void MapOverlay::rectangle(int x,int y,int w,int h,std::uint32_t color) {
    const int x0=std::max(0,x),y0=std::max(0,y),x1=std::min(int(sidebar_width_ ? sidebar_width_ : 256),x+w),y1=std::min(240,y+h);
    if(x1>x0 && y1>y0)rectangles_.push_back({unsigned(x0),unsigned(y0),unsigned(x1-x0),unsigned(y1-y0),color});
}
void MapOverlay::text(int x,int y,const char* value,std::uint32_t color) {
    for(;*value;++value,x+=6) {
        const auto* rows=ui_glyph(*value);
        for(int row=0;row<7;++row)for(int col=0;col<5;) {
            if(!(rows[row]&(16>>col))){++col;continue;}
            const auto begin=col;
            while(col<5 && (rows[row]&(16>>col)))++col;
            rectangle(x+begin,y+row,col-begin,1,color);
        }
    }
}
void MapOverlay::update(std::shared_ptr<const golgo::host::MazeMap> state) {
    if(state_==state && !world_ && !sidebar_width_)return;
    clear();state_=std::move(state);
    if(!state_ || !state_->available())return;
    rectangle(0,0,256,240,0xff101a27);
    text(8,8,"MAZE MAP",0xff88e6dd);
    golgo::host::draw_maze_map(*state_,*this,8,24,240,160);
    text(8,196,"YOU",0xffff3939);text(76,196,"DOOR",0xffffc574);text(148,196,"STAIRS",0xff67d8c8);
    text(8,210,"TRAP",0xffff963d);text(76,210,"ENEMY",0xffed68df);
    text(8,226,"MAP OR BACK TO CLOSE",0xff88e6dd);
}
void MapOverlay::update_sidebar(std::shared_ptr<const golgo::host::MazeMap> state,unsigned width,const std::string& password) {
    width=std::min(width,256u);
    if(state_==state && !world_ && sidebar_width_==width && sidebar_password_==password)return;
    clear();state_=std::move(state);sidebar_width_=width;sidebar_password_=password;
    if(!state_ || !state_->available() || width<50)return;
    rectangle(0,0,width,240,0xff101a27);text(2,8,"MAZE MAP",0xff88e6dd);
    if(!password.empty())text(0,18,password.c_str(),0xffffde79);
    golgo::host::draw_maze_map(*state_,*this,2,30,width-4,150);
    text(2,190,"YOU",0xffff3939);text(2,200,"DOOR",0xffffc574);
    text(2,210,"STAIRS",0xff67d8c8);text(2,220,"TRAP",0xffff963d);
    text(2,230,"ENEMY",0xffed68df);
}
void MapOverlay::update(std::shared_ptr<const golgo::host::OverworldMap> state,int pan_x,int pan_y) {
    if(world_==state && !state_ && pan_x_==pan_x && pan_y_==pan_y)return;
    clear();world_=std::move(state);pan_x_=pan_x;pan_y_=pan_y;
    if(!world_ || !world_->available())return;
    rectangle(0,0,256,240,0xff101a27);text(8,8,"OVERWORLD MAP",0xff88e6dd);
    text(8,22,"VISITED AREAS / SCHEMATIC",0xffaebfce);
    const auto* current=world_->find(world_->current_area());
    const int focus_x=current ? current->x+int(world_->current_cell()) : 0,focus_y=current ? current->y : 0;
    constexpr int size=12;
    const auto px=[&](int x){return 122+(x-focus_x-pan_x_)*size;};
    const auto py=[&](int y){return 108+(y-focus_y-pan_y_)*size;};
    const auto rect=[&](int x,int y,int w,int h,std::uint32_t color) {
        const int x0=std::max(8,x),y0=std::max(36,y),x1=std::min(248,x+w),y1=std::min(188,y+h);
        if(x1>x0 && y1>y0)rectangle(x0,y0,x1-x0,y1-y0,color);
    };
    for(const auto& link:world_->connections()) {
        const auto* a=world_->find(link.from);const auto* b=world_->find(link.to);if(!a || !b)continue;
        const int ax=px(a->x+link.from_cell)+size/2,ay=py(a->y)+size/2;
        const int bx=px(b->x+link.to_cell)+size/2,by=py(b->y)+size/2;
        const auto color=link.maze ? 0xffffc574u : 0xff79c8b4u;
        rect(ax,std::min(ay,by),1,std::abs(by-ay)+1,color);rect(std::min(ax,bx),by,std::abs(bx-ax)+1,1,color);
        if(link.maze)rect(ax-1,(ay+by)/2-1,3,3,color);
    }
    for(const auto& room:world_->rooms())for(unsigned cell=0;cell<room.cells;++cell)if(room.discovered&(1u<<cell)) {
        const int x=px(room.x+cell),y=py(room.y);rect(x,y,size,size,0xff78afc4);
        rect(x+1,y+1,size-2,size-2,room.compact ? 0xff536d9c : 0xff24475c);
        if(cell && (room.discovered&(1u<<(cell-1))))rect(x-1,y+3,2,size-6,0xff24475c);
    }
    for(const auto& link:world_->connections())if(link.maze)for(unsigned end=0;end<2;++end) {
        const auto* room=world_->find(end ? link.to : link.from);if(!room)continue;
        rect(px(room->x+(end ? link.to_cell : link.from_cell))+size/2-1,py(room->y)+size-1,3,3,0xffffc574);
    }
    if(current) {
        const int x=px(current->x+int(world_->current_cell()))+3+int(world_->player_fraction()*(size-6)),y=py(current->y)+size/2;
        for(int row=-2;row<=2;++row)rect(x-(std::abs(row)==2 ? 1 : 2),y+row,std::abs(row)==2 ? 3 : 5,1,0xffff3939);
    }
    text(8,196,"YOU",0xffff3939);text(76,196,"SCENE",0xff91a9e0);text(148,196,"MAZE LINK",0xffffc574);
    text(8,210,"D-PAD PAN / A CENTER",0xff88e6dd);text(8,226,"MAP OR BACK TO CLOSE",0xff88e6dd);
}
void MapOverlay::paint(std::array<std::uint32_t,256*240>& pixels) const noexcept {
    for(const auto& rect:rectangles_)for(unsigned row=rect.y;row<rect.y+rect.height;++row)
        std::fill_n(pixels.data()+row*256+rect.x,rect.width,rect.color);
}
}
