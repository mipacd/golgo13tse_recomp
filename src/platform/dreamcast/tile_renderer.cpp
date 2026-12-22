#include "tile_renderer.hpp"
#include "display_palette.hpp"
#include "tile_sampling.hpp"
#include <algorithm>
#include <stdexcept>
#include <vector>

namespace golgo13::dreamcast {
namespace {
void submit_rectangle(float x,float y,float width,float height,float z,std::uint32_t color,
               float u0=0,float v0=0,float u1=0,float v1=0) {
#ifdef GOLGO_NATIVE_DC_SCALAR_QUAD_PROBE
    // Diagnostic comparison only; game targets always use the batched strip.
    pvr_vertex_t vertex{};vertex.flags=PVR_CMD_VERTEX;vertex.z=z;vertex.argb=color;
    vertex.x=x;vertex.y=y;vertex.u=u0;vertex.v=v0;pvr_prim(&vertex,sizeof(vertex));
    vertex.x=x+width;vertex.u=u1;pvr_prim(&vertex,sizeof(vertex));
    vertex.x=x;vertex.y=y+height;vertex.u=u0;vertex.v=v1;pvr_prim(&vertex,sizeof(vertex));
    vertex.flags=PVR_CMD_VERTEX_EOL;vertex.x=x+width;vertex.u=u1;pvr_prim(&vertex,sizeof(vertex));
#else
    // One contiguous strip keeps the same four hardware vertex commands,
    // while acquiring/submitting the store-queue stream only once per quad.
    static_assert(sizeof(pvr_vertex_t)==32,"Unexpected PowerVR vertex ABI");
    alignas(32) pvr_vertex_t vertices[4]{};
    const float right=x+width,bottom=y+height;
    for(unsigned i=0;i<4;++i) {
        auto& vertex=vertices[i];
        vertex.flags=i==3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        vertex.x=(i&1) ? right : x;vertex.y=(i&2) ? bottom : y;
        vertex.z=z;vertex.argb=color;
        vertex.u=(i&1) ? u1 : u0;vertex.v=(i&2) ? v1 : v0;
    }
    pvr_prim(vertices,sizeof(vertices));
#endif
}
}
template<class Draw> bool TileRenderer::render_bands(Draw&& draw){
    const unsigned count=output_ ? output_->bands() : 1;
    for(output_band_=0;output_band_<count;++output_band_){
        if(!draw()){
            if(output_band_)throw std::runtime_error("Incomplete native output bands");
            return false;
        }
    }
    if(output_)output_->finish_frame();
    output_band_=0;return true;
}
void TileRenderer::begin_scene(){
    if(output_){if(!output_->begin_band(output_band_))throw std::runtime_error("Native output band rejected");}
    else pvr_scene_begin();
}
void TileRenderer::end_scene(){
    if(output_){if(!output_->finish_band())throw std::runtime_error("Native output band failed");}
    else pvr_scene_finish();
}
void TileRenderer::rectangle(float x,float y,float width,float height,float z,std::uint32_t color,
    float u0,float v0,float u1,float v1){
    if(canvas_pass_)submit_rectangle(x,y,width,height,z,color,u0,v0,u1,v1);
    else {
        const auto first=viewport_.point(x,y,output_band_),last=viewport_.point(x+width,y+height,output_band_);
        // Preserve the original arithmetic for the standard 480p path.
        if(!output_ || output_->mode()==VideoMode::Standard480)submit_rectangle(x,y,width,height,z,color,u0,v0,u1,v1);
        else submit_rectangle(first[0],first[1],last[0]-first[0],last[1]-first[1],z,color,u0,v0,u1,v1);
    }
}
void TileRenderer::present(const native::TileFrame& frame,const native::HealthBarOverlay& health,const std::vector<native::HudRectangle>& overlay){
    render_bands([&]{draw_frame(frame,health,overlay);return true;});
}
bool TileRenderer::present_sidescroll(const native::SideScrollFrame& frame,const native::HealthBarOverlay& health){
    return render_bands([&]{return draw_sidescroll(frame,health);});
}
bool TileRenderer::present_maze(const golgo::host::MazeSceneFrame& scene,const native::MazeSpriteOverlay& artwork,
    const native::HealthBarOverlay& health,const std::vector<native::HudRectangle>& overlay){
    return render_bands([&]{return draw_maze(scene,artwork,health,overlay);});
}
void TileRenderer::present_overlay(const std::vector<native::HudRectangle>& rectangles,const std::vector<native::HudRectangle>& extra){
    render_bands([&]{draw_overlay(rectangles,extra);return true;});
}
bool TileRenderer::initialize(const decomp::NativeCartridgeImage& image) {
    constexpr unsigned width=tile_atlas_size,height=tile_atlas_size,page_bytes=width*height/2;
    std::vector<std::uint8_t> packed(page_bytes*tile_atlas_pages);
    const auto& chr=image.character_data();
    for(unsigned tile=0;tile<chr.size()/16;++tile)for(unsigned y=0;y<tile_atlas_cell;++y)for(unsigned x=0;x<tile_atlas_cell;++x) {
        const auto sx=std::clamp(int(x)-int(tile_atlas_border),0,7);
        const auto sy=std::clamp(int(y)-int(tile_atlas_border),0,7);
        const auto color=((chr[tile*16+sy]>>(7-sx))&1)|(((chr[tile*16+sy+8]>>(7-sx))&1)<<1);
        const auto local=tile%tile_atlas_tiles;
        const auto index=tile_atlas_page(tile)*width*height+((local/32)*tile_atlas_cell+y)*width+(local%32)*tile_atlas_cell+x;
        packed[index/2]|=color<<((index&1)*4);
    }
    // Reuse the allocation when optional content changes. Finish outstanding
    // GPU reads before replacing its texels; no borrowed CHR pointer survives.
    if(!atlas_)atlas_=pvr_mem_malloc(packed.size());
    if(!atlas_)return false;
    pvr_wait_ready();pvr_wait_render_done();
    for(unsigned page=0;page<tile_atlas_pages;++page)
        pvr_txr_load_ex(packed.data()+page*page_bytes,
            static_cast<std::uint8_t*>(atlas_)+page*page_bytes,width,height,PVR_TXRLOAD_4BPP);
    pvr_poly_cxt_t context;
    pvr_poly_cxt_col(&context,PVR_LIST_OP_POLY);context.gen.culling=PVR_CULLING_NONE;
    pvr_poly_compile(&backdrop_,&context);
    for(unsigned page=0;page<tile_atlas_pages;++page)for(unsigned bank=0;bank<64;++bank) {
        pvr_poly_cxt_txr(&context,PVR_LIST_PT_POLY,PVR_TXRFMT_PAL4BPP|PVR_TXRFMT_4BPP_PAL(bank),
            width,height,static_cast<std::uint8_t*>(atlas_)+page*page_bytes,PVR_FILTER_NONE);
        context.gen.culling=PVR_CULLING_NONE;pvr_poly_compile(&headers_[page*64+bank],&context);
    }
    return true;
}
void TileRenderer::draw_sidebar(){
    if(!sidebar_)return;
    float depth=16.f;
    for(const auto& q:sidebar_->rectangles()){
        rectangle(native_x_+256*native_sx_+q.x*native_sy_,native_y_+q.y*native_sy_,q.width*native_sy_,q.height*native_sy_,depth,q.color);
        depth+=.001f;
    }
}
void TileRenderer::upload_palettes(const std::array<std::array<std::uint32_t,4>,64>& palettes,unsigned used){
    pvr_wait_ready();
    bool changed=!palette_format_set_;
    for(unsigned bank=0;bank<used;++bank)
        changed=changed || !palette_valid_[bank] || uploaded_palettes_[bank]!=palettes[bank];
    if(!changed)return;
    // TA readiness allows a new scene while the preceding renderer is still
    // reading global palette RAM. Fence actual changes, retaining overlap on
    // unchanged frames. The cache also spans native/wide/maze transitions.
    pvr_wait_render_done();
    if(!palette_format_set_){pvr_set_pal_format(PVR_PAL_ARGB8888);palette_format_set_=true;}
    for(unsigned bank=0;bank<used;++bank)if(!palette_valid_[bank] || uploaded_palettes_[bank]!=palettes[bank]){
        for(unsigned c=0;c<4;++c)pvr_set_pal_entry(bank*16+c,palettes[bank][c]);
        uploaded_palettes_[bank]=palettes[bank];palette_valid_[bank]=true;
    }
}
void TileRenderer::draw_frame(const native::TileFrame& frame,const native::HealthBarOverlay& health_bar,const std::vector<native::HudRectangle>& overlay) {
    if(!atlas_ || !frame.ready())throw std::runtime_error("Incomplete GPU tile frame");
    std::array<std::array<std::uint32_t,4>,64> palettes{};
    std::vector<std::array<unsigned,8>> bindings(frame.bands().size());
    unsigned used=0;
    for(unsigned b=0;b<frame.bands().size();++b)for(unsigned group=0;group<8;++group) {
        std::array<std::uint32_t,4> colors{};
        for(unsigned c=1;c<4;++c)colors[c]=native::display_palette[frame.bands()[b].colors[group*4+c]&511];
        unsigned bank=0;while(bank<used && palettes[bank]!=colors)++bank;
        if(bank==used) {
            if(used==palettes.size())throw std::runtime_error("Too many GPU palette groups");
            palettes[used++]=colors;
        }
        bindings[b][group]=bank;
    }
    upload_palettes(palettes,used);
    begin_scene();pvr_list_begin(PVR_LIST_OP_POLY);pvr_prim(&backdrop_,sizeof(backdrop_));
    for(const auto& band:frame.bands())rectangle(native_x_,native_y_+band.first_row*native_sy_,256*native_sx_,(band.end_row-band.first_row)*native_sy_,
        .5f,native::display_palette[band.colors[0]&511]);
    float hud_depth=3.f;
    for(const auto& quad:health_bar.rectangles()) {
        rectangle(native_x_+quad.x*native_sx_,native_y_+quad.y*native_sy_,quad.width*native_sx_,quad.height*native_sy_,hud_depth,quad.color);
        hud_depth+=.001f;
    }
    for(const auto& rect:overlay){rectangle(native_x_+rect.x*native_sx_,native_y_+rect.y*native_sy_,rect.width*native_sx_,rect.height*native_sy_,hud_depth,rect.color);hud_depth+=.001f;}
    draw_sidebar();
    pvr_list_finish();pvr_list_begin(PVR_LIST_PT_POLY);
    unsigned previous=tile_atlas_pages*64;
    for(unsigned b=0;b<frame.bands().size();++b)for(const auto& quad:frame.bands()[b].quads) {
        const auto bank=tile_atlas_page(quad.tile)*64+bindings[b][quad.palette];
        if(bank!=previous){pvr_prim(&headers_[bank],sizeof(pvr_poly_hdr_t));previous=bank;}
        const auto uv=tile_atlas_coordinates(quad);
        rectangle(native_x_+quad.x*native_sx_,native_y_+quad.y*native_sy_,quad.width*native_sx_,quad.height*native_sy_,
            quad.palette>=4 ? 2.f : 1.f,0xFFFFFFFF,
            uv.u0,uv.v0,uv.u1,uv.v1);
    }
    pvr_list_finish();end_scene();
}
void TileRenderer::shutdown() {
    if(atlas_){pvr_wait_ready();pvr_wait_render_done();pvr_mem_free(atlas_);atlas_=nullptr;}
    if(sidescroll_canvas_){pvr_wait_ready();pvr_wait_render_done();pvr_mem_free(sidescroll_canvas_);sidescroll_canvas_=nullptr;}
    palette_valid_.fill(false);palette_format_set_=false;
}
bool TileRenderer::draw_sidescroll(const native::SideScrollFrame& frame,const native::HealthBarOverlay& health){
    if(!atlas_ || !frame.ready() || frame.bands().empty())return false;
    const unsigned width=frame.bands().front().view.layout.width;
    if((width!=427 && width!=560) || !std::all_of(frame.bands().begin(),frame.bands().end(),[&](const auto& band){return band.background_valid && band.view.layout.extended && unsigned(band.view.layout.width)==width;}))return false;
    struct Layer {const std::vector<native::TileQuad>* commands;std::array<unsigned,8> bindings{};float depth=1,xscale=1;};
    std::vector<Layer> layers;std::array<std::array<std::uint32_t,4>,64> palettes{};unsigned used=0;
    const auto layer=[&](const auto& commands,const auto& colors,float depth,float xscale=1.f){Layer value;value.commands=&commands;value.depth=depth;value.xscale=xscale;
        std::array<bool,8> referenced{};for(const auto& q:commands)referenced[q.palette]=true;
        for(unsigned group=0;group<8;++group)if(referenced[group]){std::array<std::uint32_t,4> palette{};
            for(unsigned c=1;c<4;++c)palette[c]=native::display_palette[colors[group*4+c]&511];
            unsigned bank=0;while(bank<used && palettes[bank]!=palette)++bank;if(bank==used){if(used==64)return false;palettes[used++]=palette;}value.bindings[group]=bank;}
        layers.push_back(std::move(value));return true;};
    for(const auto& band:frame.bands())if(!layer(band.background,band.colors,1) || !layer(band.overlay_background,band.live_colors,3) ||
        !layer(band.sprites,band.colors,4) || !layer(band.overlay_sprites,band.live_colors,5) || !layer(band.hud,band.live_colors,9,1.25f))return false;
    upload_palettes(palettes,used);
    const float scale=std::min(viewport_.reference_width()/width,2.f);
    const float left=(!output_ || output_->mode()==VideoMode::Standard480)
        ? 0.f : (viewport_.reference_width()-width*scale)/2;
    const float top=(480-240*scale)/2;
    begin_scene();
    pvr_list_begin(PVR_LIST_OP_POLY);
    pvr_prim(&backdrop_,sizeof(backdrop_));
    rectangle(0,0,viewport_.reference_width(),480,.1f,0xff000000);
    for(const auto& band:frame.bands()){
        rectangle(left,top+band.first_row*scale,width*scale,
            (band.end_row-band.first_row)*scale,.5f,native::display_palette[band.colors[0]&511]);
        if(band.view.dialogue){
            const int first=std::max(0,band.view.layout.native_x);
            const int last=std::min<int>(width,band.view.layout.native_x+256);
            if(last>first)rectangle(left+first*scale,top+band.first_row*scale,
                (last-first)*scale,(band.end_row-band.first_row)*scale,2,
                native::display_palette[band.live_colors[0]&511]);
        }
    }
    float depth=10;
    for(const auto& rect:health.rectangles()){
        rectangle(left+rect.x*1.25f*scale,top+rect.y*scale,
            rect.width*1.25f*scale,rect.height*scale,depth,rect.color);
        depth+=.001f;
    }
    pvr_list_finish();
    pvr_list_begin(PVR_LIST_PT_POLY);
    unsigned previous=tile_atlas_pages*64;
#ifdef GOLGO_NATIVE_DC_SUBMISSION_TIMING
    const auto submission_started=timer_ns_gettime64();
    std::uint32_t submitted_bytes=0;
#endif
    for(const auto& value:layers)for(const auto& quad:*value.commands){
        const auto bank=tile_atlas_page(quad.tile)*64+value.bindings[quad.palette];
#ifdef GOLGO_NATIVE_DC_SUBMISSION_TIMING
        submitted_bytes+=4*sizeof(pvr_vertex_t)+(bank!=previous ? sizeof(pvr_poly_hdr_t) : 0);
#endif
        if(bank!=previous){pvr_prim(&headers_[bank],sizeof(headers_[bank]));previous=bank;}
        const auto uv=tile_atlas_coordinates(quad);
        rectangle(left+quad.x*value.xscale*scale,top+quad.y*scale,
            quad.width*value.xscale*scale,quad.height*scale,value.depth,
            0xffffffff,uv.u0,uv.v0,uv.u1,uv.v1);
    }
#ifdef GOLGO_NATIVE_DC_SUBMISSION_TIMING
    submission_stats_={timer_ns_gettime64()-submission_started,0,submitted_bytes};
#endif
    pvr_list_finish();
    end_scene();
    return true;
}
bool TileRenderer::draw_maze(const golgo::host::MazeSceneFrame& scene,const native::MazeSpriteOverlay& artwork,
    const native::HealthBarOverlay& health_bar,const std::vector<native::HudRectangle>& overlay) {
    maze_stats_={false,scene.truncated,false,unsigned(scene.triangles.size()),unsigned(artwork.tiles.size()),
        unsigned(artwork.counters.size()+health_bar.rectangles().size()+overlay.size())};
    if(!atlas_ || scene.triangles.empty())return false;
    // Leave room for list headers and KOS housekeeping in the 1 MiB vertex
    // buffer. Reject before beginning a scene, so the host can use native 2D.
    const std::size_t bytes=scene.triangles.size()*3*sizeof(pvr_vertex_t)+
        artwork.tiles.size()*(4*sizeof(pvr_vertex_t)+sizeof(pvr_poly_hdr_t))+
        maze_stats_.rectangles*4*sizeof(pvr_vertex_t)+4096;
    if(scene.triangles.size()>1024 || bytes>900000){maze_stats_.budget_exceeded=true;return false;}
    std::array<std::array<std::uint32_t,4>,64> palettes{};
    std::vector<unsigned> bindings;bindings.reserve(artwork.tiles.size());unsigned used=0;
    for(const auto& tile:artwork.tiles){
        unsigned bank=0;while(bank<used && palettes[bank]!=tile.colors)++bank;
        if(bank==used){if(used==palettes.size()){maze_stats_.budget_exceeded=true;return false;}palettes[used++]=tile.colors;}
        bindings.push_back(bank);
    }
    upload_palettes(palettes,used);
    begin_scene();pvr_list_begin(PVR_LIST_OP_POLY);pvr_prim(&backdrop_,sizeof(backdrop_));
    rectangle(0,0,viewport_.reference_width(),480,.5f,0xFF000000);
    // The shared builder emits cells far-to-near. Preserve that painter order
    // using monotonically nearer constant depth per triangle. This matches
    // the SDL backend without sorting intersecting panels by their centroids.
    float depth=1.f;
    for(const auto& triangle:scene.triangles){
        alignas(32) pvr_vertex_t vertices[3]{};
        for(unsigned i=0;i<3;++i){
            auto& vertex=vertices[i];vertex.flags=i==2 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
            const auto point=viewport_.point(native_x_+triangle.vertices[i].x*native_sx_,native_y_+triangle.vertices[i].y*native_sy_,output_band_);
            vertex.x=point[0];vertex.y=point[1];
            vertex.z=depth;vertex.argb=triangle.vertices[i].color;
        }
        pvr_prim(vertices,sizeof(vertices));
        depth+=1.f/4096;
    }
    // Opaque HUD commands are submitted first, but remain above punch-through
    // artwork via depth. Geometry/artwork/HUD occupy disjoint depth ranges.
    depth=8.f;
    for(const auto& rect:artwork.counters){rectangle(native_x_+rect.x*native_sx_,native_y_+rect.y*native_sy_,rect.width*native_sx_,rect.height*native_sy_,depth,rect.color);depth+=1.f/4096;}
    for(const auto* rectangles:{&health_bar.rectangles(),&overlay})for(const auto& rect:*rectangles){
        rectangle(native_x_+rect.x*native_sx_,native_y_+rect.y*native_sy_,rect.width*native_sx_,rect.height*native_sy_,depth,rect.color);depth+=1.f/4096;
    }
    // Perspective surfaces may extend past the original view. PVR user clips
    // have tile-sized boundaries, so cover the exact floating pane bounds on
    // the GPU. Artwork stays below the matte; sidebar commands stay above it.
    const float right=native_x_+256*native_sx_,bottom=native_y_+240*native_sy_;
    const auto matte=[this](float x,float y,float w,float h){if(w>0 && h>0)rectangle(x,y,w,h,12.f,0xff000000);};
    matte(0,0,viewport_.reference_width(),native_y_);matte(0,bottom,viewport_.reference_width(),480-bottom);
    matte(0,native_y_,native_x_,240*native_sy_);matte(right,native_y_,viewport_.reference_width()-right,240*native_sy_);
    draw_sidebar();
    pvr_list_finish();pvr_list_begin(PVR_LIST_PT_POLY);unsigned previous=tile_atlas_pages*64;depth=2.f;
    for(unsigned i=0;i<artwork.tiles.size();++i){
        const auto& quad=artwork.tiles[i].quad;const auto bank=tile_atlas_page(quad.tile)*64+bindings[i];
        if(bank!=previous){pvr_prim(&headers_[bank],sizeof(pvr_poly_hdr_t));previous=bank;}
        const auto uv=tile_atlas_coordinates(quad);
        rectangle(native_x_+quad.x*native_sx_,native_y_+quad.y*native_sy_,quad.width*native_sx_,quad.height*native_sy_,depth,0xFFFFFFFF,uv.u0,uv.v0,uv.u1,uv.v1);
        depth+=1.f/4096;
    }
    pvr_list_finish();end_scene();maze_stats_.active=true;return true;
}
void TileRenderer::present_map(const native::MazeMapOverlay& overlay,const std::vector<native::HudRectangle>& extra) {
    present_overlay(overlay.rectangles(),extra);
}
void TileRenderer::draw_overlay(const std::vector<native::HudRectangle>& rectangles,const std::vector<native::HudRectangle>& extra) {
    if(!atlas_ || rectangles.empty())throw std::runtime_error("Incomplete native UI overlay");
    if(rectangles.size()+extra.size()>native::MazeMapOverlay::maximum_stock_rectangles)
        throw std::runtime_error("Native map exceeds PowerVR vertex budget");
    pvr_wait_ready();begin_scene();pvr_list_begin(PVR_LIST_OP_POLY);pvr_prim(&backdrop_,sizeof(backdrop_));
    float depth=1.f;
    for(const auto& rect:rectangles) {
        rectangle(native_x_+rect.x*native_sx_,native_y_+rect.y*native_sy_,rect.width*native_sx_,rect.height*native_sy_,depth,rect.color);
        depth+=.001f;
    }
    for(const auto& rect:extra){rectangle(native_x_+rect.x*native_sx_,native_y_+rect.y*native_sy_,rect.width*native_sx_,rect.height*native_sy_,depth,rect.color);depth+=.001f;}
    pvr_list_finish();end_scene();
}
} // namespace golgo13::dreamcast
