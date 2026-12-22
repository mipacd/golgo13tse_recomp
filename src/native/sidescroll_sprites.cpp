#include "sidescroll_sprites.hpp"
#include "sidescroll_frame.hpp"
#include "actor_sprite_layout.hpp"
#include "native_memory_bus.hpp"
#include "sprite_occupancy.hpp"
#include <algorithm>
#include <stdexcept>
namespace golgo13::native {
using namespace decomp;
struct SideScrollSprites::Workspace {
    std::array<SpriteOccupancy::Row,240> opaque{},claimed{};
    std::array<int,560> scene_merge{},hud_merge{};
};
SideScrollSprites::SideScrollSprites(){native_.capture_sprite_layers(true);}
SideScrollSprites::~SideScrollSprites()=default;
namespace {
int signed_byte(unsigned value){return value<128 ? int(value) : int(value)-256;}
void append_run(std::vector<TileQuad>& output,std::array<int,560>& merge,const TileQuad& q){
    const int index=merge[q.x];
    if(index>=0){auto& old=output[index];
        if(old.x==q.x && old.y+old.height==q.y && old.tile==q.tile && old.width==q.width && old.palette==q.palette &&
            old.source_x==q.source_x && old.source_y+old.height==q.source_y && old.flip_x==q.flip_x && old.source_y+old.height<8){++old.height;return;}}
    merge[q.x]=static_cast<int>(output.size());output.push_back(q);
}
}
void SideScrollSprites::freeze(const SceneController& scene) noexcept {
    room_=scene.rooms().state().active_room;phase_=static_cast<unsigned>(scene.phase());
    room_chr_={scene.rooms().state().chr_bank_zero,scene.rooms().state().chr_bank_one};
    const auto& state=scene.room_code_zero_action().state();count_=std::min<unsigned>(state.active_object_count,15);
    for(unsigned i=0;i<count_;++i)actors_[i]={state.object_type_codes[i],state.object_template_indices[i],state.object_byte_0b[i],
        state.object_oam_offsets[i],(state.object_byte_09[i]&15)*256+state.object_byte_0a[i]};
    flight_=scene.sprites().state().flight;projectiles_=scene.sprites().state().projectiles;
}
void SideScrollSprites::append(SideScrollBand& band,const TileBand& native,const NativeCartridgeImage& assets,
    const NativeVideoReadView& video,const NativePpuRegisterState& registers,const std::array<std::uint8_t,256>& oam,bool reveal_left){
    band.live_colors=native.colors;
    if(!band.view.layout.extended)return;
    const unsigned width=band.view.layout.width;
    if(width>560)throw std::logic_error("Oversized composed sprite band");
    if(!workspace_)workspace_=std::make_unique<Workspace>();
    auto& workspace=*workspace_;
    const int native_x=band.view.layout.native_x;
    const bool context=room_==band.view.room && phase_>=3 && phase_<=5;
    const bool owned=context && projectiles_.room==room_;
    const bool flight=context && flight_.room==room_;
    fragments_.clear();
    for(const auto& layer:native.sprite_layers){
        if(layer.quad.y<band.first_row || layer.quad.y>=band.end_row)continue;
        const unsigned slot=layer.slot;
        if(owned && !band.view.dialogue && slot>=14+projectiles_.first_sprite() && slot<14+projectiles_.first_sprite()+projectiles_.projected_count())continue;
        auto q=layer.quad;const bool hud=slot>=56;
        int x=q.x+(hud ? 0 : native_x);
        if(flight && !band.view.dialogue && slot>=14 && slot<19)x=int(flight_.viewport_x)+int(q.x)-oam[0x3b];
        const int left=std::max(0,x),right=std::min(int(width),x+q.width);
        if(left>=right)continue;
        q.source_x+=left-x;q.x=left;q.width=right-left;
        fragments_.push_back({q,hud ? slot-56 : 64+slot,layer.occluded,hud});
    }
    if(band.view.dialogue){
        for(auto q:native.quads)if(q.palette<4 && q.y+q.height>band.first_row && q.y<band.end_row){
            const int x=native_x+q.x,left=std::max(0,x),right=std::min(int(width),x+q.width);
            if(left>=right)continue;q.source_x+=left-x;q.x=left;q.width=right-left;
            const unsigned top=std::max(band.first_row,unsigned(q.y)),bottom=std::min(band.end_row,unsigned(q.y)+q.height);
            q.source_y+=top-q.y;q.y=top;q.height=bottom-top;band.overlay_background.push_back(q);
        }
    }
    const unsigned sprite_height=(registers.control&32) ? 16 : 8;
    const auto tile_id=[&](unsigned pattern){return band.view.dialogue ?
        unsigned(room_chr_[(pattern>>12)&1]&31)*256+(pattern&4095)/16 : unsigned(video.tile_id(pattern));};
    const auto pattern_byte=[&](unsigned pattern){return band.view.dialogue ?
        assets.character_data()[tile_id(pattern)*16+(pattern&15)] : video.pattern(pattern);};
    const auto sprite=[&](int x,int y,std::uint8_t tile,std::uint8_t attributes,unsigned priority,bool outside_only){
        if(!(registers.mask&16))return;
        for(int sy=std::max<int>(y,band.first_row);sy<std::min<int>(y+sprite_height,band.end_row);++sy){
            const unsigned row=(attributes&128) ? sprite_height-1-(sy-y) : sy-y;
            const unsigned pattern=sprite_height==16 ? (tile&1)*4096+(tile&254)*16+(row/8)*16+row%8 : ((registers.control&8) ? 4096 : 0)+tile*16+row;
            const auto low=pattern_byte(pattern),high=pattern_byte(pattern+8);
            unsigned run=8;
            const auto flush=[&](unsigned end){if(run==8)return;TileQuad q;
                q.tile=tile_id(pattern);q.x=x+run;q.y=sy;q.source_x=run;q.source_y=row%8;q.width=end-run;q.height=1;q.palette=4+(attributes&3);q.flip_x=(attributes&64)!=0;
                fragments_.push_back({q,priority,false,false,(attributes&32)!=0,true});run=8;};
            for(unsigned dx=0;dx<8;++dx){const int at=x+dx;const unsigned shift=(attributes&64) ? dx : 7-dx;
                const bool opaque=((low|high)>>shift)&1;
                const bool left_masked = !(registers.mask & 4) && !reveal_left &&
                    at >= native_x && at < native_x + 8;
                const bool visible=at>=0 && at<int(width) && !left_masked &&
                    (!(outside_only || band.view.dialogue) || at<native_x || at>=native_x+256) && opaque;
                if(visible){if(run==8)run=dx;}else flush(dx);
            }flush(8);
        }
    };
    if(context){
        if(owned)for(unsigned i=0;i<projectiles_.capacity();++i){const auto& shot=projectiles_.shots[i];if(shot.active)
            sprite(shot.world_x-band.view.world_left,shot.y+1,projectiles_.tile(),shot.attributes,64+14+projectiles_.first_sprite()+i,false);}
        for(unsigned i=0;i<count_;++i){const auto& actor=actors_[i];if(!(actor.type&64))continue;
            const auto layout=ActorSpriteLayout::ground(assets,actor.type,actor.variant);if(!layout)continue;
            for(unsigned component=0;component<layout->size();++component){const auto q=layout->component(component);
                const int carry=unsigned(actor.y)+q.y>255;
                const unsigned priority=actor.oam ? 64+actor.oam/4+component : 128+i*32+component;
                sprite(actor.world_x-band.view.world_left+signed_byte(q.x)+carry,int(actor.y)+signed_byte(q.y)+1,q.tile,q.attributes,priority,(actor.type&128)!=0);
            }
        }
    }
    // Only boolean occupancy is resolved here. Tile color and all scaling
    // remain GPU work; no wide software color framebuffer is allocated.
    for(unsigned y=band.first_row;y<band.end_row;++y){workspace.opaque[y].fill(0);workspace.claimed[y].fill(0);}
    // Only world fragments behind scenery query this mask. Native fragments
    // already carry their captured occlusion; HUD/front fragments never query
    // it. Skip background decoding for all other rows, without changing any
    // fragment's claim/priority or the GPU's tile/color work.
    std::array<bool,240> needs_background{};bool any_background=false;
    for(const auto& f:fragments_)if(f.behind && !f.occluded && !f.hud){needs_background[f.quad.y]=true;any_background=true;}
    const auto& chr=assets.character_data();
    if(any_background)for(const auto& q:band.background)for(unsigned dy=0;dy<q.height;++dy){
        const unsigned y=q.y+dy;if(y<band.first_row || y>=band.end_row || !needs_background[y])continue;
        const unsigned at=q.tile*16+q.source_y+dy;
        SpriteOccupancy::paint(workspace.opaque[y],q.x,q.source_x,q.width,q.flip_x,chr[at]|chr[at+8]);
    }
    std::stable_sort(fragments_.begin(),fragments_.end(),[](const auto& a,const auto& b){return a.priority<b.priority;});
    workspace.scene_merge.fill(-1);workspace.hud_merge.fill(-1);
    for(const auto& fragment:fragments_){const auto& q=fragment.quad;unsigned run=q.width;
        const auto flush=[&](unsigned end){if(run==q.width)return;auto part=q;part.x+=run;part.source_x+=run;part.width=end-run;
            auto& output=fragment.hud ? band.hud : band.view.dialogue && !fragment.world ? band.overlay_sprites : band.sprites;append_run(output,fragment.hud ? workspace.hud_merge : workspace.scene_merge,part);run=q.width;};
        for(unsigned dx=0;dx<q.width;++dx){const unsigned x=q.x+dx;
            bool visible=fragment.hud || !SpriteOccupancy::test(workspace.claimed[q.y],x);
            if(visible && !fragment.hud)SpriteOccupancy::mark(workspace.claimed[q.y],x);
            visible=visible && !fragment.occluded && (!fragment.behind || !SpriteOccupancy::test(workspace.opaque[q.y],x));
            if(band.view.dialogue && !fragment.hud && !fragment.world)visible=visible && int(x)>=native_x && int(x)<native_x+256;
            if(visible){if(run==q.width)run=dx;}else flush(dx);
        }flush(q.width);
    }
}
} // namespace golgo13::native
