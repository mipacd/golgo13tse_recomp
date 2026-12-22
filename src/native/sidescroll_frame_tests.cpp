#include "sidescroll_frame.hpp"
#include "capture_fixture.hpp"
#include "display_palette.hpp"
#include <filesystem>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
using namespace golgo::host;
namespace {
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
std::vector<std::uint8_t> load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary); require(bool(file), "Missing scenery assets");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
SceneSnapshot room_scene(const NativeCartridgeImage& image, unsigned room, unsigned phase, unsigned camera) {
    SceneSnapshot state;
    const auto* definition = image.rooms().room(room);
    require(definition && definition->parameters, "Missing room definition");
    state.phase_state.phase = static_cast<GameplayPhase>(phase);
    state.room.active_room = room; state.room.coarse_scroll = camera / 256; state.room.fine_scroll = camera;
    state.room.parameters.bytes = *definition->parameters;
    state.room.palette_option_high = definition->record.option_high;
    state.room.palette_option_low = definition->record.option_low;
    return state;
}
void geometry(const NativeCartridgeImage& image) {
    SceneController scene;
    for (const auto aspect : {AspectRatio::Wide16x9, AspectRatio::Wide21x9}) {
        const int width = aspect == AspectRatio::Wide16x9 ? 427 : 560;
        for (unsigned camera = 0; camera < 2048; ++camera) {
            scene.restore(room_scene(image, 1, 3, camera));
            const auto view = SideScrollView::capture(aspect, scene, image.rooms(), camera & 255);
            require(view.sidescroll && view.layout.extended && view.layout.width == width && view.world_width == 2016 &&
                view.world_left >= 0 && view.world_left + width <= 2016 &&
                view.camera - view.layout.native_x == view.world_left, "City view escaped its sky/exit extent");
            if (!camera) require(view.layout.native_x == 0, "Stage start did not extend to the right");
        }
        scene.restore(room_scene(image, 9, 4, 0));
        const auto flight = SideScrollView::capture(aspect, scene, image.rooms(), 0);
        require(flight.layout.extended && flight.layout.native_x == 0, "Flight extension acquired a centering delay");
        auto state = room_scene(image, 1, 3, 100);
        state.opening.prg_bank_shadow = 3; state.encounter.return_prg_bank = 0; state.encounter.route = BankThreeRoute::Encounter;
        scene.restore(state);
        const auto dialogue = SideScrollView::capture(aspect, scene, image.rooms(), 0);
        require(dialogue.dialogue && dialogue.layout.extended && dialogue.camera == 100, "Dialogue lost the room viewport");
        for (unsigned bank : {2,4,5}) {
            state.opening.prg_bank_shadow = bank; scene.restore(state);
            const auto view = SideScrollView::capture(aspect, scene, image.rooms(), 100);
            require(!view.layout.extended && view.layout.native_x == (width-256)/2, "Banked scene was widened");
        }
        scene.restore(room_scene(image, 0, 7, 0));
        require(!SideScrollView::capture(aspect,scene,image.rooms(),0).layout.extended, "Small scene room was widened");
        scene.restore(room_scene(image, 0, 3, 0));
        require(!SideScrollView::capture(aspect,scene,image.rooms(),0).layout.extended, "Single-page scenery was stretched to a wide canvas");
    }
}
void quad(std::vector<std::uint16_t>& pixels, unsigned width, const TileQuad& q,
          const std::array<std::uint16_t,32>& colors, const std::vector<std::uint8_t>& chr) {
    require(q.width && q.height && q.x+q.width<=width && q.y+q.height<=240 && q.source_x+q.width<=8 &&
        q.source_y+q.height<=8 && q.palette<4 && q.tile*16u+15<chr.size(), "Invalid native scenery command");
    for(unsigned dy=0;dy<q.height;++dy)for(unsigned dx=0;dx<q.width;++dx) {
        const auto at=q.tile*16+q.source_y+dy, bit=7-q.source_x-dx;
        const auto color=((chr[at]>>bit)&1)|(((chr[at+8]>>bit)&1)<<1);
        if(color)pixels[(q.y+dy)*width+q.x+dx]=colors[q.palette*4+color];
    }
}
std::vector<std::uint16_t> render(const SideScrollFrame& frame, const NativeCartridgeImage& assets) {
    require(frame.ready() && !frame.bands().empty(), "Missing native scenery frame");
    const unsigned width=frame.bands().front().view.layout.width;
    std::vector<std::uint16_t> pixels(width*240);
    unsigned end=0;
    for(const auto& band:frame.bands()) {
        require(band.first_row==end && band.end_row<=240, "Broken native scenery bands"); end=band.end_row;
        std::fill(pixels.begin()+band.first_row*width,pixels.begin()+band.end_row*width,band.colors[0]);
        for(const auto& q:band.background)quad(pixels,width,q,band.colors,assets.character_data());
    }
    require(end==240,"Incomplete native scenery frame"); return pixels;
}
void screenshot(const std::filesystem::path& path, unsigned width, const std::vector<std::uint16_t>& pixels) {
    std::ofstream file(path,std::ios::binary);file<<"P6\n"<<width<<" 240\n255\n";
    for(auto index:pixels){const auto c=display_palette[index&511];const char rgb[]{char(c>>16),char(c>>8),char(c)};file.write(rgb,3);}
    require(bool(file),"Cannot write scenery capture");
}
void dialogue_cache(const std::shared_ptr<const NativeCartridgeImage>& assets) {
    FrameDevices devices;NativeMemoryBus bus(assets,devices);NativePpuMemory video;
    SceneController scene;auto state=room_scene(*assets,1,3,0);scene.restore(state);
    std::array<std::uint16_t,32> colors{};for(unsigned i=0;i<32;++i)colors[i]=i;
    NativePpuRegisterState registers;registers.mask=0x1e;
    SideScrollFrame frame(AspectRatio::Wide16x9);frame.begin();
    frame.append(scene,assets->rooms(),assets->room_tiles(),video.read_view(bus),registers,colors,0,240,0,BackgroundSource::Scroll);
    frame.complete();const auto original=render(frame,*assets);
    require(frame.bands()[0].background_valid,"Initial room scenery unavailable");
    state.opening.prg_bank_shadow=3;state.encounter.return_prg_bank=0;state.encounter.route=BankThreeRoute::Encounter;scene.restore(state);
    auto font_mapping=bus.state();font_mapping.mapper.control=0x1c;
    font_mapping.mapper.chr_zero=31;font_mapping.mapper.chr_one=13;
    require(bus.restore(font_mapping),"Cannot stage temporary font mapping");
    registers.temporary_address=0x2884;frame.begin();
    // Split a previously whole frozen band, as the dialogue's own raster may.
    for(unsigned first : {0,80,160})frame.append(scene,assets->rooms(),assets->room_tiles(),video.read_view(bus),registers,colors,first,first+80,0,BackgroundSource::Scroll);
    frame.complete();require(render(frame,*assets)==original && frame.bands().size()==3,"Dialogue reinterpreted text CHR/palette as scenery");
    require(!frame.set_aspect(static_cast<AspectRatio>(3)) && frame.aspect()==AspectRatio::Wide16x9,"Invalid aspect mutated presentation");
    frame.invalidate();require(!frame.ready(),"Invalidated scenery stayed published");
    frame.begin();frame.append(scene,assets->rooms(),assets->room_tiles(),video.read_view(bus),registers,colors,0,240,0,BackgroundSource::Scroll);frame.complete();
    require(frame.bands()[0].view.layout.extended && frame.bands()[0].background_valid && render(frame,*assets)==original,
        "Cold dialogue depends on previous presentation history");
    colors.fill(0x0f);frame.begin();
    frame.append(scene,assets->rooms(),assets->room_tiles(),video.read_view(bus),registers,colors,0,240,0,BackgroundSource::Scroll);frame.complete();
    const auto faded=render(frame,*assets);
    require(std::all_of(faded.begin(),faded.end(),[](auto color){return color==0x0f;}),"Outer scenery ignored the live palette fade");
    state.opening.prg_bank_shadow=0;state.room.palette_option_high=255;scene.restore(state);
    frame.begin();frame.append(scene,assets->rooms(),assets->room_tiles(),video.read_view(bus),registers,colors,0,240,0,BackgroundSource::Scroll);frame.complete();
    require(!frame.bands()[0].background_valid && frame.bands()[0].background.empty(),"Unknown layout published partial scenery");
}
void captured(const std::shared_ptr<const NativeCartridgeImage>& assets, const std::string& fixture, const std::filesystem::path& output) {
    unsigned comparisons=0, scenes=0;std::array<unsigned,3> modes{};
    for(const auto& capture:test::captured_checkpoints(fixture,assets)) {
        for(const auto aspect:{AspectRatio::Wide16x9,AspectRatio::Wide21x9}) {
            auto control=std::make_unique<FrameRuntime>(assets),game=std::make_unique<FrameRuntime>(assets);
            require(control->restore(capture.checkpoint) && game->restore(capture.checkpoint),"Cannot restore scenery capture");
            SideScrollFrame frame(aspect);TileFrame native;game->set_sidescroll_output(&frame);game->set_tile_output(&native);
            bool pictured=false;
            for(unsigned tick=0;tick<16;++tick) {
                const auto input=tick<8 ? 0 : 0x41;
                const auto a=control->update(input),b=game->update(input);
                require(a.status==NativeStepStatus::Advanced && b.status==a.status && game->memory().cpu_ram==control->memory().cpu_ram &&
                    game->display().pixels()==control->display().pixels() && game->display().pcm()==control->display().pcm(),"Scenery capture changed game execution/output");
                require(frame.ready(),"Completed update did not publish scenery geometry");
                const auto pixels=render(frame,*assets);const unsigned width=frame.bands()[0].view.layout.width;
                std::vector<std::uint16_t> background(256*240);
                for(const auto& band:native.bands()) {
                    std::fill(background.begin()+band.first_row*256,background.begin()+band.end_row*256,band.colors[0]);
                    for(const auto& q:band.quads)if(q.palette<4)quad(background,256,q,band.colors,assets->character_data());
                }
                bool valid=false;
                for(const auto& band:frame.bands())if(band.background_valid) {
                    valid=true;
                    for(unsigned y=std::max(48u,band.first_row);y<std::min(208u,band.end_row);++y)
                        for(unsigned x=16;x<232;++x) {
                            const int destination=band.view.layout.native_x+int(x);if(destination<0 || destination>=int(width))continue;
                            require(pixels[y*width+destination]==background[y*256+x],"Decoded scenery differs from native background: "+capture.name+" at "+std::to_string(x)+","+std::to_string(y));
                            ++comparisons;
                        }
                }
                if(valid && !pictured) {
                    screenshot(output/(std::to_string(scenes)+"-"+std::to_string(width)+".ppm"),width,pixels);pictured=true;
                    if(b.route==0 && b.phase>=3 && b.phase<=5)++modes[b.phase-3];
                }
            }
            std::vector<std::uint8_t> a,b;std::string error;
            require(control->export_save(a,error) && game->export_save(b,error) && a==b,"Scenery capture changed portable game save");
            game->reset();require(!frame.ready(),"Reset retained a prior room's scenery");
        }
        ++scenes;
    }
    require(comparisons && modes[0] && modes[1] && modes[2],"Scenery ground/flight/water coverage missing");
    std::cout<<scenes<<" contexts, "<<comparisons<<" matching native background pixels; ground/flight/water="<<modes[0]<<'/'<<modes[1]<<'/'<<modes[2]<<"; unchanged RAM/PCM/pixels/saves\n";
}
}
int main(int argc,char** argv){try{
    require(argc==4,"Expected assets, captures and output directory");const std::filesystem::path directory=argv[1],output=argv[3];std::filesystem::create_directories(output);
    auto assets=std::make_shared<const NativeCartridgeImage>(load(directory/"prg.bin"),load(directory/"chr.bin"));
    geometry(*assets);dialogue_cache(assets);captured(assets,argv[2],output);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
