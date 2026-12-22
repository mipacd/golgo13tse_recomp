#include "maze_map.hpp"
#include <algorithm>
#include <cstdlib>
#include <utility>

namespace golgo::host {
unsigned maze_edge(std::uint8_t geometry,unsigned facing) {return (geometry>>((facing&3)*2))&3;}
const MazeMapFloor* MazeMap::current_floor() const {
    for (const auto& floor:floors_) if (floor.identity==current_) return &floor;
    return nullptr;
}
void MazeMap::observe(const MazeMapObservation& sample) {
    const bool moving=motion_ready_ && sample.movement_valid && current_==sample.floor &&
        std::abs(int(x_)-sample.x)+std::abs(int(y_)-sample.y)==1;
    const unsigned old_x=x_,old_y=y_;
    active_=false;
    const unsigned count=sample.width*sample.height;
    if (!sample.active || !sample.width || !sample.height || sample.width>16 || sample.height>16 || count>256 || sample.x>=sample.width || sample.y>=sample.height || sample.facing>3) {motion_ready_=false;return;}
    auto found=std::find_if(floors_.begin(),floors_.end(),[&](const MazeMapFloor& floor){return floor.identity==sample.floor;});
    if (found==floors_.end()) {
        if (floors_.size()>=18) return;
        MazeMapFloor floor;floor.identity=sample.floor;floor.width=sample.width;floor.height=sample.height;floor.cells.resize(count);
        floors_.push_back(std::move(floor));found=floors_.end()-1;
    }
    if (found->width!=sample.width || found->height!=sample.height) return;
    auto& cell=found->cells[sample.y*sample.width+sample.x];
    const auto share=[&](unsigned x,unsigned y,unsigned facing,unsigned edge,bool passage) {
        const auto update=[&](MazeMapCell& target,unsigned direction) {
            target.geometry=static_cast<std::uint8_t>((target.geometry&~(3u<<(direction*2)))|(edge<<(direction*2)));
            target.known_edges|=static_cast<std::uint8_t>(1u<<direction);
            if (passage) target.passages|=static_cast<std::uint8_t>(1u<<direction);
        };
        update(found->cells[y*found->width+x],facing);
        const int nx=int(x)+(facing==1 ? 1 : facing==3 ? -1 : 0),ny=int(y)+(facing==2 ? 1 : facing==0 ? -1 : 0);
        if (nx>=0 && nx<found->width && ny>=0 && ny<found->height) {
            auto& neighbor=found->cells[ny*found->width+nx];
            // A ladder is a vertical connection on one face of a solid wall.
            // Seeing the corridor behind that wall must not erase its stairs.
            if (neighbor.explored && edge!=2 && maze_edge(neighbor.geometry,(facing+2)&3)!=2) update(neighbor,(facing+2)&3);
        }
    };
    if (!cell.explored) {
        cell.geometry=sample.geometry;
        for (unsigned f=0;f<4;++f) {
            const int nx=int(sample.x)+(f==1 ? 1 : f==3 ? -1 : 0),ny=int(sample.y)+(f==2 ? 1 : f==0 ? -1 : 0);
            if (nx<0 || nx>=found->width || ny<0 || ny>=found->height) continue;
            const auto& neighbor=found->cells[ny*found->width+nx];const unsigned opposite=(f+2)&3;
            if (neighbor.explored && (neighbor.known_edges&(1u<<opposite)) && maze_edge(neighbor.geometry,opposite)!=2 && maze_edge(sample.geometry,f)!=2) {
                cell.geometry=static_cast<std::uint8_t>((cell.geometry&~(3u<<(f*2)))|(maze_edge(neighbor.geometry,opposite)<<(f*2)));
                cell.known_edges|=static_cast<std::uint8_t>(1u<<f);
                if (neighbor.passages&(1u<<opposite)) cell.passages|=static_cast<std::uint8_t>(1u<<f);
            }
        }
    }
    cell.explored=true;
    if (sample.features_valid) {
        const unsigned mask=3u<<(sample.facing*2);
        share(sample.x,sample.y,sample.facing,maze_edge(sample.geometry,sample.facing),false);
        // The current view also exposes its immediate left/right boundary.
        // Seed unknown side edges, but never overwrite a known direct view
        // (or a dynamic trap wall) using a later lateral inference.
        for (unsigned offset:{1u,3u}) {
            const unsigned side=(sample.facing+offset)&3;
            if (!(cell.known_edges&(1u<<side))) share(sample.x,sample.y,side,maze_edge(sample.geometry,side),false);
        }
        cell.features[sample.facing]=sample.features&7;
        if(sample.enemy_directions_valid){
            for(unsigned direction=0;direction<4;++direction){
                cell.features[direction]&=static_cast<std::uint8_t>(~MazeEnemy);
                if(sample.enemy_directions&(1u<<direction))cell.features[direction]|=MazeEnemy;
            }
        }
        if (!(sample.features&MazeClosedWall) && !(sample.geometry&mask)) {
            const int nx=sample.x+(sample.facing==1 ? 1 : sample.facing==3 ? -1 : 0);
            const int ny=sample.y+(sample.facing==2 ? 1 : sample.facing==0 ? -1 : 0);
            if (nx>=0 && nx<found->width && ny>=0 && ny<found->height) {
                auto& neighbor=found->cells[ny*found->width+nx];const unsigned opposite=(sample.facing+2)&3;
                if (neighbor.explored && (neighbor.features[opposite]&MazeClosedWall)) {
                    // A newly observed open approach supersedes a cached closed
                    // drop wall from its reverse side. Never reveal a new cell.
                    neighbor.features[opposite]&=static_cast<std::uint8_t>(~(MazeTrap|MazeClosedWall));
                    neighbor.geometry&=static_cast<std::uint8_t>(~(3u<<(opposite*2)));
                }
            }
        }
    }
    if (moving && old_x<found->width && old_y<found->height) {
        const unsigned facing=sample.x>old_x ? 1 : sample.x<old_x ? 3 : sample.y>old_y ? 2 : 0;
        const auto route=maze_edge(found->cells[old_y*found->width+old_x].geometry,facing);
        share(old_x,old_y,facing,route>=2 ? route : 0,true);
    }
    current_=sample.floor;x_=sample.x;y_=sample.y;facing_=sample.facing;active_=true;motion_ready_=true;
}
std::vector<std::uint8_t> MazeMap::serialize() const {
    std::vector<std::uint8_t> out{'M','M','0','3',static_cast<std::uint8_t>(floors_.size()),static_cast<std::uint8_t>(current_),static_cast<std::uint8_t>(current_>>8),x_,y_,facing_,static_cast<std::uint8_t>(active_)};
    for (const auto& floor:floors_) {
        out.insert(out.end(),{static_cast<std::uint8_t>(floor.identity),static_cast<std::uint8_t>(floor.identity>>8),floor.width,floor.height});
        for (const auto& cell:floor.cells) {out.push_back(cell.explored);out.push_back(cell.geometry);out.insert(out.end(),cell.features.begin(),cell.features.end());out.push_back(cell.known_edges);out.push_back(cell.passages);}
    }
    return out;
}
bool MazeMap::restore(const std::uint8_t* data,std::size_t length) {
    if (!data || length<11 || data[0]!='M' || data[1]!='M' || data[2]!='0' || (data[3]!='1' && data[3]!='2' && data[3]!='3') || data[4]>18 || data[9]>3 || data[10]>1) return false;
    const unsigned stride=data[3]=='3' ? 8 : 6;
    const unsigned feature_limit=data[3]=='1' ? 3 : 7;
    MazeMap candidate;std::size_t p=11;
    for (unsigned i=0;i<data[4];++i) {
        if (p+4>length) return false;
        MazeMapFloor floor;floor.identity=data[p]+256u*data[p+1];floor.width=data[p+2];floor.height=data[p+3];p+=4;
        const unsigned count=floor.width*floor.height;
        if (!floor.width || !floor.height || floor.width>16 || floor.height>16 || count>256 || p+count*stride>length) return false;
        for (const auto& existing:candidate.floors_) if (existing.identity==floor.identity) return false;
        floor.cells.resize(count);
        for (auto& cell:floor.cells) {
            if (data[p]>1) return false;
            cell.explored=data[p++];cell.geometry=data[p++];
            for (auto& feature:cell.features) {feature=data[p++];if (feature>feature_limit || (!cell.explored && feature)) return false;}
            if (data[3]=='3') {cell.known_edges=data[p++];cell.passages=data[p++];if (cell.known_edges>15 || cell.passages>15 || (cell.passages&~cell.known_edges)) return false;}
            if (!cell.explored && (cell.geometry || cell.known_edges || cell.passages)) return false;
        }
        candidate.floors_.push_back(std::move(floor));
    }
    if (p!=length) return false;
    candidate.current_=data[5]+256u*data[6];candidate.x_=data[7];candidate.y_=data[8];candidate.facing_=data[9];candidate.active_=data[10];
    const auto* floor=candidate.current_floor();
    if (candidate.active_ && (!floor || candidate.x_>=floor->width || candidate.y_>=floor->height || !floor->cells[candidate.y_*floor->width+candidate.x_].explored)) return false;
    // A validated active map already owns its preceding pose. Preserve the
    // next real crossing after load, including asymmetric stock layout bytes.
    // Inactive maps still require a fresh observation before inferring motion.
    candidate.motion_ready_=candidate.active_;
    *this=std::move(candidate);return true;
}
void draw_maze_map(const MazeMap& map,MazeMapCanvas& canvas,int left,int top,int area_width,int area_height) {
    const auto* floor=map.current_floor();if (!floor || !map.available() || area_width<=0 || area_height<=0) return;
    const int size=std::min({40,area_width/static_cast<int>(floor->width),area_height/static_cast<int>(floor->height)});
    if (size<4) return;
    const int origin_x=left+(area_width-size*floor->width)/2,origin_y=top+(area_height-size*floor->height)/2;
    const auto rect=[&](int x,int y,int w,int h,std::uint32_t color){
        const int x0=std::max(left,x),y0=std::max(top,y);
        const int x1=std::min(left+area_width,x+w),y1=std::min(top+area_height,y+h);
        if(x1>x0 && y1>y0)canvas.rectangle(x0,y0,x1-x0,y1-y0,color);
    };
    // Fill first, so a later neighbor cannot paint over a directional wall.
    for (unsigned cy=0;cy<floor->height;++cy) for (unsigned cx=0;cx<floor->width;++cx)
        if (floor->cells[cy*floor->width+cx].explored) rect(origin_x+cx*size+1,origin_y+cy*size+1,size-1,size-1,0xff24475c);
    for (unsigned cy=0;cy<floor->height;++cy) for (unsigned cx=0;cx<floor->width;++cx) {
        const auto& cell=floor->cells[cy*floor->width+cx];if (!cell.explored) continue;
        const int x=origin_x+cx*size,y=origin_y+cy*size,c=size/2;
        for (unsigned facing=0;facing<4;++facing) {
            unsigned edge=maze_edge(cell.geometry,facing);
            const int nx=static_cast<int>(cx)+(facing==1 ? 1 : facing==3 ? -1 : 0);
            const int ny=static_cast<int>(cy)+(facing==2 ? 1 : facing==0 ? -1 : 0);
            bool closed=cell.features[facing]&MazeClosedWall;
            if (nx>=0 && nx<floor->width && ny>=0 && ny<floor->height) {
                const auto& neighbor=floor->cells[ny*floor->width+nx];
                if (neighbor.explored) {
                    const unsigned opposite=(facing+2)&3,other=maze_edge(neighbor.geometry,opposite);
                    closed=closed || (neighbor.features[opposite]&MazeClosedWall);
                    const bool known=cell.known_edges&(1u<<facing),other_known=neighbor.known_edges&(1u<<opposite);
                    if ((cell.passages&(1u<<facing)) || (neighbor.passages&(1u<<opposite))) edge=edge>=2 ? edge : other>=2 ? other : 0;
                    else if (other_known && !known) edge=other;
                    else if (!known && !other_known && edge!=other) edge=0;
                    if(other==2 && other_known && edge==1)edge=2;
                    // Actual views share one boundary. Never invent an inset
                    // wall to reconcile conflicting, unobserved ROM fields.
                }
            }
            if (closed) edge=1;
            const int ex=x+(facing==1 ? size : facing==3 ? 0 : c),ey=y+(facing==0 ? 0 : facing==2 ? size : c);
            if (edge) rect(ex-(facing&1 ? 1 : c),ey-(facing&1 ? c : 1),facing&1 ? 2 : size,facing&1 ? size : 2,edge==1 ? 0xffc3d5df : edge==2 ? 0xff67d8c8 : 0xffffc574);
            if (edge==2) { // A small staircase on its known interaction edge.
                const int r=std::max(2,size/6);
                for (int s=0;s<3;++s) rect(ex-r+s*r/2,ey+r-s*r/2,std::max(1,r/2),std::max(1,r/2),0xff67d8c8);
            }
            const int inset=std::max(1,size/8);
            const int mx=facing==1 ? ex-inset : facing==3 ? ex+inset : ex;
            const int my=facing==0 ? ey+inset : facing==2 ? ey-inset : ey;
            const int r=std::max(1,size/12);
            if (cell.features[facing]&MazeTrap) for (int a=-r;a<=r;++a) {rect(mx+a,my+a,1,1,0xffff963d);rect(mx+a,my-a,1,1,0xffff963d);}
            if (cell.features[facing]&MazeEnemy) rect(mx-r,my-r,2*r+1,2*r+1,0xffed68df);
        }
    }
    const int cx=origin_x+map.x()*size+size/2,cy=origin_y+map.y()*size+size/2,r=std::max(2,size/4);
    for (int dy=-r;dy<=r;++dy) for (int dx=-r;dx<=r;++dx) {
        if (std::abs(dx)>(dy+r)/2) continue;
        int x=dx,y=dy;
        switch (map.facing()) {case 1:x=-dy;y=dx;break;case 2:x=-dx;y=-dy;break;case 3:x=dy;y=-dx;break;default:break;}
        rect(cx+x,cy+y,1,1,0xffff3939);
    }
}
void paint_maze_map(const MazeMap& map,std::uint32_t* pixels,int width,int height,int left,int top,int area_width,int area_height) {
    if(!pixels || width<=0 || height<=0)return;
    struct Pixels final : MazeMapCanvas {
        std::uint32_t* pixels;int width,height;
        Pixels(std::uint32_t* data,int w,int h):pixels(data),width(w),height(h){}
        void rectangle(int x,int y,int w,int h,std::uint32_t color) override {
            for(int row=std::max(0,y);row<std::min(height,y+h);++row)
                for(int col=std::max(0,x);col<std::min(width,x+w);++col)pixels[row*width+col]=color;
        }
    } canvas(pixels,width,height);
    draw_maze_map(map,canvas,left,top,area_width,area_height);
}
}
