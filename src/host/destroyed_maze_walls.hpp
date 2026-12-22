#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <utility>

namespace golgo::host {
struct MazeWallKey {
    std::uint16_t floor=0;
    std::uint8_t x=0,y=0,direction=0;
    bool operator==(const MazeWallKey& other) const {
        return floor==other.floor && x==other.x && y==other.y && direction==other.direction;
    }
};
// Persistent physical edges, shared by opposite approaches and floor aliases.
// This class has no dependency on CPU RAM, SDL, rendering, or platform APIs.
class DestroyedMazeWalls {
public:
    static bool key(std::uint16_t floor,unsigned x,unsigned y,unsigned facing,MazeWallKey& result) {
        if (x>=16 || y>=16 || facing>=4) return false;
        if (facing==2) {++y;facing=0;}
        if (facing==3) {if (!x) return false;--x;facing=1;}
        result={floor,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<std::uint8_t>(facing)};
        return true;
    }
    bool contains(std::uint16_t floor,unsigned x,unsigned y,unsigned facing) const {
        MazeWallKey wall;
        return key(floor,x,y,facing,wall) && std::find(walls_.begin(),walls_.end(),wall)!=walls_.end();
    }
    void remember(std::uint16_t floor,unsigned x,unsigned y,unsigned facing) {
        MazeWallKey wall;
        if (key(floor,x,y,facing,wall) && !contains(floor,x,y,facing) && walls_.size()<4096) walls_.push_back(wall);
    }
    std::size_t size() const {return walls_.size();}
    void clear() {walls_.clear();}
    std::vector<std::uint8_t> serialize() const {
        std::vector<std::uint8_t> data{'M','W','0','1',static_cast<std::uint8_t>(size()),static_cast<std::uint8_t>(size()>>8)};
        for (const auto& wall:walls_) data.insert(data.end(),{static_cast<std::uint8_t>(wall.floor),static_cast<std::uint8_t>(wall.floor>>8),wall.x,wall.y,wall.direction});
        return data;
    }
    bool restore(const std::uint8_t* data,std::size_t length) {
        if (!data || length<6 || data[0]!='M' || data[1]!='W' || data[2]!='0' || data[3]!='1') return false;
        const unsigned count=data[4]+256u*data[5];
        if (count>4096 || length!=6+count*5) return false;
        DestroyedMazeWalls candidate;
        for (unsigned i=0;i<count;++i) {
            const auto* p=data+6+5*i;
            MazeWallKey wall{static_cast<std::uint16_t>(p[0]+256u*p[1]),p[2],p[3],p[4]};
            if (wall.x>=16 || wall.y>16 || wall.direction>1 || (wall.direction==1 && wall.y==16) ||
                std::find(candidate.walls_.begin(),candidate.walls_.end(),wall)!=candidate.walls_.end()) return false;
            candidate.walls_.push_back(wall);
        }
        *this=std::move(candidate);return true;
    }
private:
    std::vector<MazeWallKey> walls_;
};
}
