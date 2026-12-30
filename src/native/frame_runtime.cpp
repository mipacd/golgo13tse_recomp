#include "frame_runtime.hpp"
#include "checkpoint_codec.hpp"
#include "content_assets.hpp"
#include "scenery_edges.hpp"
#include "sidescroll_frame.hpp"

#include <algorithm>
#include <stdexcept>

namespace golgo13::native {
using namespace decomp;
namespace {
std::array<std::uint16_t,32> band_colors(const NativePpuMemoryState& memory,std::uint8_t mask) {
    std::array<std::uint16_t,32> colors{};
    const auto color_mask=(mask&1) ? 0x30 : 0x3F;
    const auto emphasis=static_cast<std::uint16_t>((mask>>5)<<6);
    for(unsigned i=0;i<colors.size();++i) {
        const auto physical=(i&3)==0 ? i&15 : i;
        colors[i]=static_cast<std::uint16_t>((memory.palette[physical]&color_mask)|emphasis);
    }
    return colors;
}
}

void FrameDevices::begin_frame() {
    rendered_rows_=0;
    native_pixels_skipped_=false;native_raster_rows_=0;
    health_bar_.begin();
    if(tile_output_)tile_output_->begin();
    if(sidescroll_output_)sidescroll_output_->begin();
    registers_.set_vblank(true);
    registers_.set_sprite_zero_hit(false);
    registers_.set_sprite_overflow(false);
}

void FrameDevices::set_tile_output(TileFrame* output,bool retain_pixels) {
    if(!output && !retain_pixels)throw std::invalid_argument("Missing native tile output");
    tile_output_=output;retain_pixels_=retain_pixels;
}
void FrameDevices::set_sidescroll_output(SideScrollFrame* output,bool retain_native_pixels) {
    sidescroll_output_=output;
    retain_sidescroll_pixels_=retain_native_pixels;
    if(output)output->invalidate();
}

bool FrameDevices::restore_video(const NativePpuMemoryState& memory,
    const NativePpuRegisterState& registers) noexcept {
    NativePpuMemory next_memory;NativePpuRegisters next_registers;
    if(!next_memory.restore(memory) || !next_registers.restore(registers))return false;
    memory_=next_memory;registers_=next_registers;
    health_bar_.begin();
    rendered_rows_=0;pixels_.fill(0);background_.fill(0);
    if(sidescroll_output_)sidescroll_output_->invalidate();
    return true;
}

FrameDeviceState FrameDevices::snapshot() const noexcept {
    return {memory_.snapshot(),registers_.snapshot(),controllers_.snapshot(),
            sound_.snapshot(),audio_fraction_};
}

bool FrameDevices::restore(const FrameDeviceState& state) noexcept {
    NativePpuMemory memory;NativePpuRegisters registers;PsgAudio sound;
    if(state.audio_fraction>=600988 || !memory.restore(state.video) ||
       !registers.restore(state.registers) || !sound.restore(state.sound))return false;
    memory_=memory;registers_=registers;controllers_.restore(state.controllers);
    health_bar_.begin();
    sound_=sound;audio_fraction_=state.audio_fraction;
    rendered_rows_=0;pixels_.fill(0);background_.fill(0);pcm_.clear();
    if(tile_output_)tile_output_->begin();
    if(sidescroll_output_)sidescroll_output_->invalidate();
    return true;
}

std::uint8_t FrameDevices::read_io(NativeMemoryBus& bus,std::uint16_t address,std::uint8_t open) {
    if (const auto reg=NativePpuRegisters::decode(address))
        return registers_.read_settled(bus,memory_,*reg,NativePpuAccess::blanking()).value;
    if (address==0x4016) return controllers_.read_player_one(open);
    if (address==0x4017) return controllers_.read_player_two(open);
    if (address==0x4015) {
        return sound_.read_status(open);
    }
    return open;
}

void FrameDevices::write_io(NativeMemoryBus& bus,NativeIoWrite write) {
    if (const auto reg=NativePpuRegisters::decode(write.address)) {
        registers_.write_settled(bus,memory_,*reg,write.value,NativePpuAccess::blanking());
        return;
    }
    if (write.address==0x4014) {
        auto target=registers_.state().oam_address;
        const auto base=static_cast<std::uint16_t>(write.value<<8);
        for (unsigned i=0;i<256;++i) memory_.write_oam(target++,bus.read(static_cast<std::uint16_t>(base+i)));
        return;
    }
    if (write.address>=0x4000 && write.address<=0x4017) {
        if (write.address==0x4016) controllers_.write_strobe(write.value);
        else sound_.write(static_cast<PsgRegister>(write.address-0x4000),write.value);
    }
}

std::optional<std::uint8_t> FrameDevices::peek_ppu_memory(const NativeMemoryBus& bus,std::uint16_t address) const {
    return memory_.read(bus,address);
}

void FrameDevices::wait_for_vblank(NativeMemoryBus&) {
    registers_.set_vblank(true);
    registers_.set_sprite_zero_hit(false);
}

void FrameDevices::wait_for_sprite_zero_hit(NativeMemoryBus& bus) {
    // Preserve the already drawn top band before a scripted scroll/palette
    // change. Raster waits are explicit game events, not polling loops.
    draw_rows(bus,std::min(height,static_cast<unsigned>(memory_.state().oam[0])+1));
    registers_.set_sprite_zero_hit(true);
    registers_.set_vblank(false);
}

void FrameDevices::elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t) {
    // Translated busy-wait durations do not schedule host CPU work. Timed scene
    // effects will be expressed as display events rather than hardware clocks.
}

void FrameDevices::present_background_band(NativeMemoryBus& bus,BackgroundBand band) {
    if(band.first_row>band.end_row || band.end_row>height || band.first_row>rendered_rows_ ||
        static_cast<unsigned>(band.source)>static_cast<unsigned>(BackgroundSource::VideoAddress))
        throw std::invalid_argument("Invalid/noncontiguous native background band");
    draw_rows(bus,band.end_row,band.source==BackgroundSource::VideoAddress ? band.first_row : 0,band.source);
}

void FrameDevices::draw_rows(const NativeMemoryBus& bus,unsigned end,unsigned source_first_row,BackgroundSource source) {
    end=std::min(end,height);
    if(end<=rendered_rows_)return;
    const auto& state=registers_.state();
    const auto t=source==BackgroundSource::VideoAddress ? state.address : state.temporary_address;
    const unsigned scroll_x=((t>>10)&1)*256+(t&31)*8+state.fine_x;
    const unsigned scroll_y=((t>>11)&1)*240+((t>>5)&31)*8+((t>>12)&7);
    const auto colors=band_colors(memory_.state(),state.mask);
    const auto video=memory_.read_view(bus);
    std::optional<SceneryEdges> edge_policy;
    if(screen_fill_)edge_policy.emplace(true,scenery_scene_,scenery_assets_ ? &scenery_assets_->rooms() : nullptr,
        scenery_assets_ ? &scenery_assets_->room_tiles() : nullptr,scroll_x,
        scenery_assets_ ? &scenery_assets_->panoramas() : nullptr);
    const auto* edges=edge_policy && edge_policy->active() ? &*edge_policy : nullptr;
    if(health_bar_enabled_)health_bar_.capture(video,state,memory_.state().oam,colors,rendered_rows_,end);
    if(tile_output_)tile_output_->append(video,state,memory_.state().oam,colors,
        rendered_rows_,end,source_first_row,source,edges);
    if(sidescroll_output_ && scenery_scene_ && scenery_assets_){
        sidescroll_output_->append(*scenery_scene_,scenery_assets_->rooms(),scenery_assets_->room_tiles(),
            video,state,colors,rendered_rows_,end,source_first_row,source,edges);
        sidescroll_output_->append_sprites(*scenery_assets_,video,state,memory_.state().oam,colors,
            rendered_rows_,end,source_first_row,source,edges);
    }
    if(!retain_pixels_){rendered_rows_=end;return;}
    if(!retain_sidescroll_pixels_ && sidescroll_output_ && !sidescroll_output_->bands().empty()){
        const auto& band=sidescroll_output_->bands().back();
        if(band.background_valid && band.view.layout.extended){native_pixels_skipped_=true;rendered_rows_=end;return;}
    }
    native_raster_rows_+=end-rendered_rows_;
    for (unsigned y=rendered_rows_;y<end;++y) {
        auto* row_background=background_.data()+y*width;
        auto* row_pixels=pixels_.data()+y*width;
        if(!(state.mask&8)) {
            std::fill_n(row_background,width,0);std::fill_n(row_pixels,width,colors[0]);continue;
        }
        const unsigned world_y=(y-source_first_row+scroll_y)%480,local_y=world_y%240;
        const unsigned tile_y=local_y/8;
        unsigned x=((state.mask&2) || (edges && edges->reveal(0))) ? 0 : 8;
        std::fill_n(row_background,x,0);std::fill_n(row_pixels,x,colors[0]);
        // Walk contiguous tile fragments. Mapper/attribute work belongs to a
        // fragment, and palette/grayscale/emphasis work belongs to the band;
        // neither needs repeating for every pixel on small CPUs.
        while(x<width) {
            const unsigned world_x=(x+scroll_x)&511,local_x=world_x&255;
            const unsigned tile_x=local_x/8;
            unsigned offset=local_x&7;
            unsigned count=std::min(8-offset,width-x);
            if(edges)count=std::min(count,edges->boundary(x)-x);
            const unsigned table=(world_y/240)*2+world_x/256;
            auto tile=video.tile(table,tile_x,tile_y);
            const auto replacement=edges ? edges->replacement(x,local_y,y) : std::nullopt;
            if(replacement){tile=replacement->graphic;offset=replacement->x;}
            const unsigned pattern=((state.control&16) ? 4096 : 0)+tile*16+local_y%8;
            auto low=static_cast<std::uint8_t>(video.pattern(static_cast<std::uint16_t>(pattern))<<offset);
            auto high=static_cast<std::uint8_t>(video.pattern(static_cast<std::uint16_t>(pattern+8))<<offset);
            const auto attribute=video.attribute(table,tile_x,tile_y);
            const unsigned shift=((tile_y&2)<<1)|(tile_x&2);
            const unsigned palette=(replacement ? replacement->palette : ((attribute>>shift)&3))*4;
            for(unsigned i=0;i<count;++i) {
                const auto color=static_cast<std::uint8_t>((low>>7)|((high>>6)&2));
                row_background[x+i]=color;row_pixels[x+i]=colors[color ? palette+color : 0];
                low=static_cast<std::uint8_t>(low<<1);high=static_cast<std::uint8_t>(high<<1);
            }
            x+=count;
        }
    }
    // Commit sprites with the same scene state as their background band.
    // Later palette/CHR/OAM/mask updates cannot change completed rows.
    draw_sprites(bus,rendered_rows_,end,edges);
    rendered_rows_=end;
}

void FrameDevices::finish_frame(const NativeMemoryBus& bus) {
    draw_rows(bus,height);
    if(tile_output_)tile_output_->complete();
    if(sidescroll_output_)sidescroll_output_->complete();
    if(native_pixels_skipped_ && sidescroll_output_ && !sidescroll_output_->extended_ready())rebuild_native_pixels();
}
void FrameDevices::rebuild_native_pixels(){
    // Mixed transition bands need a native fallback. Reconstruct from the
    // already captured commands; never replay game logic or apply a final
    // frame's palette/CHR mapping to earlier display bands.
    raster_native_tiles(sidescroll_output_->native_frame(),scenery_assets_->character_data(),pixels_);
    native_pixels_skipped_=false;native_raster_rows_=height;
}

void FrameDevices::draw_sprites(const NativeMemoryBus& bus,unsigned begin,unsigned end,const SceneryEdges* edges) {
    const auto& state=registers_.state();
    if (!(state.mask&16)) return;
    const auto& oam=memory_.state().oam;
    const auto colors=band_colors(memory_.state(),state.mask);
    const auto video=memory_.read_view(bus);
    const unsigned sprite_height=(state.control&32) ? 16 : 8;
    // Ownership is local to a row: 256 bytes instead of a 60 KiB stack buffer
    // on Dreamcast/handhelds. First OAM entry still owns an overlapping pixel,
    // even when that entry is hidden behind an opaque background tile.
    for(unsigned y=begin;y<end;++y) {
        std::array<bool,width> claimed{};
        for (unsigned sprite=0;sprite<64;++sprite) {
            const unsigned start_y=static_cast<unsigned>(oam[sprite*4])+1,start_x=oam[sprite*4+3];
            if(y<start_y || y>=start_y+sprite_height)continue;
            const auto tile=oam[sprite*4+1],attr=oam[sprite*4+2];
            const unsigned dy=y-start_y;
            const unsigned row=(attr&128) ? sprite_height-1-dy : dy;
            const unsigned pattern=sprite_height==16 ? (tile&1)*4096+(tile&254)*16+(row/8)*16+row%8 :
                ((state.control&8) ? 4096 : 0)+tile*16+row;
            const auto low=video.pattern(static_cast<std::uint16_t>(pattern));
            const auto high=video.pattern(static_cast<std::uint16_t>(pattern+8));
            const bool edge_mask=edges && edges->mask_row(sprite,start_y-1,start_x,tile,attr,sprite_height,low,high,colors);
            for (unsigned dx=0;dx<8 && start_x+dx<width;++dx) {
                const unsigned x=start_x+dx,at=(start_y+dy)*width+x;
                if(edge_mask && edges->reveal(x))continue;
                if (x<8 && !(state.mask&4) && !(edges && edges->reveal(x))) continue;
                const unsigned bit=(attr&64) ? dx : 7-dx;
                const auto color=((low>>bit)&1)|(((high>>bit)&1)<<1);
                if (!color || claimed[x]) continue;
                claimed[x]=true;
                if ((attr&32) && background_[at]) continue;
                pixels_[at]=colors[16+(attr&3)*4+color];
            }
        }
    }
}

FrameRuntime::FrameRuntime(std::shared_ptr<const NativeCartridgeImage> assets)
    :assets_(assets),original_assets_(assets),bus_(std::move(assets),devices_),
     survey_(std::make_shared<const MazeLayoutCatalog>(*original_assets_)),
     overworld_(std::make_shared<const OverworldLayoutCatalog>(*original_assets_)) {
    session_.configure_remember_maze_walls(remember_maze_walls_);
}
void FrameDevices::invalidate_presentation() noexcept {
    health_bar_.begin();
    rendered_rows_=0;pixels_.fill(0);background_.fill(0);pcm_.clear();
    if(tile_output_)tile_output_->begin();
    if(sidescroll_output_)sidescroll_output_->invalidate();
}
bool FrameRuntime::prepare_decensor(const std::vector<std::uint8_t>& patch,std::string& error) {
    error.clear();
    if(updating_ || decensor_enabled()){error="CONTENT CHANGE IN PROGRESS";return false;}
    auto next=make_decensor_assets(*original_assets_,patch,error);
    if(!next)return false;
    decensor_assets_=std::move(next);return true;
}
bool FrameRuntime::set_decensor(bool enabled,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    if(enabled && !decensor_assets_){error="DECENSOR.IPS UNAVAILABLE";return false;}
    const auto next=enabled ? decensor_assets_ : original_assets_;
    if(assets_==next)return true;
    bus_.replace_assets(next);assets_=next;
    devices_.invalidate_presentation();return true;
}
void FrameRuntime::set_tile_output(TileFrame* output,bool retain_pixels) {
    devices_.set_tile_output(output,retain_pixels);
    tile_output_=output;retain_pixels_=retain_pixels;
}
void FrameRuntime::set_sidescroll_output(SideScrollFrame* output,bool retain_native_pixels) {
    if(updating_)throw std::logic_error("Display capture change during native update");
    sidescroll_output_=output;retain_sidescroll_pixels_=retain_native_pixels;devices_.set_sidescroll_output(output,retain_native_pixels);
}
InputFrame FrameInputSource::sample() {
    poll_controllers(bus_);
    const auto& ram=bus_.state().cpu_ram;
    return {ram[0x10B],ram[0x10C],ram[0x10D]};
}
std::optional<InputFrame> FrameInputSource::preview(std::uint8_t previously_held) const {
    return InputFrame{buttons_,0,static_cast<std::uint8_t>(buttons_&~previously_held)};
}
void FrameDevices::configure_audio(unsigned sample_rate) {
    sound_.configure(sample_rate);audio_fraction_=0;pcm_.clear();
}
void FrameDevices::finish_audio() {
    // Same rational game cadence as the native host, without accumulating
    // a rounded samples-per-frame error or tying music speed to refresh rate.
    audio_fraction_+=sound_.state().sample_rate*10000;
    const auto samples=audio_fraction_/600988;
    audio_fraction_-=samples*600988;
    pcm_.resize(samples);
    if(audio_presentation_) {
        const auto canonical=sound_.snapshot();
        sound_.render(pcm_.data(),pcm_.size());
        audio_presentation_->render(canonical,pcm_.data(),pcm_.size());
    } else sound_.render(pcm_.data(),pcm_.size());
}
bool FrameRuntime::fm_audio_available() noexcept {
#ifdef GOLGO_NATIVE_FM
    return true;
#else
    return false;
#endif
}
bool FrameRuntime::configure_audio_rendering(golgo::host::AudioRendering mode,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    if(static_cast<unsigned>(mode)>2){error="INVALID AUDIO RENDERING";return false;}
    if(mode==audio_rendering())return true;
    std::unique_ptr<AudioPresentation> replacement;
    if(mode!=golgo::host::AudioRendering::Nes) {
#ifdef GOLGO_NATIVE_FM
        replacement=make_fm_presentation(mode,devices_.audio().state().sample_rate,session_.scene().audio().state(),*assets_,nullptr,error);
        if(!replacement)return false;
#else
        error="FM AUDIO EXCLUDED FROM THIS BUILD";return false;
#endif
    }
    audio_presentation_=std::move(replacement);devices_.set_audio_presentation(audio_presentation_.get());return true;
}
void FrameRuntime::configure_audio(unsigned sample_rate) {
    if(updating_)throw std::logic_error("Audio configuration during native update");
    const auto mode=audio_rendering();
    // Validate the new PSG configuration before replacing either audio owner.
    PsgAudio candidate(sample_rate);
#ifdef GOLGO_NATIVE_FM
    std::unique_ptr<AudioPresentation> replacement;
    if(mode!=golgo::host::AudioRendering::Nes) {
        std::string error;replacement=make_fm_presentation(mode,sample_rate,session_.scene().audio().state(),*assets_,nullptr,error);
        if(!replacement)throw std::runtime_error(error);
    }
#endif
    devices_.configure_audio(sample_rate);
#ifdef GOLGO_NATIVE_FM
    audio_presentation_=std::move(replacement);devices_.set_audio_presentation(audio_presentation_.get());
#endif
}
void FrameRuntime::reset() {
    if(updating_)throw std::logic_error("Reset during native update");
    checkpoint_ready_=false;
    generated_.reset();maze_run_progress_={};maze_run_selection_.reset();bus_.set_maze_run_challenge(false);bus_.set_maze_scenario({});
    survey_=MazeSurvey(std::make_shared<const MazeLayoutCatalog>(*original_assets_));
    survey_.reset();
    overworld_.reset();
    bus_.clear_gameplay_events();
    const auto rate=devices_.audio().state().sample_rate;
    const auto rendering=audio_rendering();
    audio_presentation_.reset();
    devices_=FrameDevices{};
    devices_.set_tile_output(tile_output_,retain_pixels_);
    devices_.set_sidescroll_output(sidescroll_output_,retain_sidescroll_pixels_);
    if(tile_output_)tile_output_->begin();
    devices_.configure_audio(rate);
    const NativeMemoryState memory{};
    if (!bus_.restore(memory)) throw std::logic_error("invalid native reset state");
    session_.power_on(bus_);
    if(rendering!=golgo::host::AudioRendering::Nes) {
        std::string error;
        if(!configure_audio_rendering(rendering,error))throw std::runtime_error(error);
    }
    session_.configure_maze_turn_audio(maze_turn_audio_);
    session_.configure_remember_maze_walls(remember_maze_walls_);
    devices_.configure_health_bar(health_bar_);
    devices_.configure_screen_fill(screen_fill_);
    checkpoint_ready_=true;
}
NativeFrameResult FrameRuntime::update(std::uint8_t buttons,NativeFrameObserver* observer) {
    if(updating_)throw std::logic_error("Reentrant native update");
    struct UpdateScope {
        bool& updating;
        explicit UpdateScope(bool& value):updating(value){updating=true;}
        ~UpdateScope(){updating=false;}
    } scope(updating_);
    checkpoint_ready_=false;
    bus_.clear_gameplay_events();
    if(observer)observer->stage(NativeFrameWork::Logic);
    devices_.buttons(buttons);
    devices_.bind_scenery(assets_.get(),&session_.scene());
    devices_.begin_frame();
    if(sidescroll_output_)sidescroll_output_->capture_sprites(session_.scene());
    session_.seed_protected_resources(bus_);
    FrameInputSource input(bus_,buttons);
    const auto result=session_.advance_owned_interrupt(bus_,&input);
    if (result.status==NativeStepStatus::Advanced){
        if(observer)observer->stage(NativeFrameWork::Display);
        devices_.finish_frame(bus_);
        survey_.observe(session_.scene().opening().state().prg_bank_shadow==4 &&
            session_.scene().phase()==GameplayPhase::BankFourHandoff,session_.scene().maze().state());
        overworld_.observe(session_.scene());
        if(observer)observer->stage(NativeFrameWork::Audio);
        devices_.finish_audio();
        if(maze_run_selection_) {
            const auto& scene=session_.scene();
            const bool maze_active=scene.opening().state().prg_bank_shadow==4 && scene.phase()==GameplayPhase::BankFourHandoff;
            const auto pending=scene.rooms().state().pending_room;
            const bool completed=generated_ ? scene.maze().state().scenario_completed :
                !maze_active && scene.opening().state().prg_bank_shadow!=4 && (pending<0x78 || pending>=0x90);
            maze_run_progress_.observe(maze_active && scene.maze().state().frame_state==8,completed,scene.vitals().state().health);
        }
    }
    if(observer)observer->stage(NativeFrameWork::Complete);
    checkpoint_ready_=result.status==NativeStepStatus::Advanced;
    const auto& ram=bus_.state().cpu_ram;
    if(checkpoint_ready_)devices_.finish_health_bar(session_.scene().vitals().state().health,ram[0xFB],ram[0x14]);
    const auto events=checkpoint_ready_ ? bus_.gameplay_events() : GameplayEvents{};
    bus_.clear_gameplay_events();
    return {result.status,session_.execution().completed_interrupts,ram[0xFB],ram[0x14],ram[0x17],
        result.status==NativeStepStatus::Advanced && result.interrupt && result.interrupt->stage_completed,events};
}

golgo::host::MazeSceneInput FrameRuntime::maze_scene(const TileFrame& frame) const noexcept {
    if(!can_continue() || !frame.ready())return {};
    const auto& scene=session_.scene();
    const bool active=scene.opening().state().prg_bank_shadow==4 && scene.phase()==GameplayPhase::BankFourHandoff;
    if(!active)return {};
    for(const auto& band:frame.bands())if(band.first_row<=120 && band.end_row>120)
        return maze_scene_input(true,generated_ ? generated_->scenario()->world() : assets_->maze_world(),
            assets_->maze_visuals(),scene.maze().state(),band.colors,band.mask,
            remember_maze_walls_ || bus_.gameplay_rules().challenge);
    return {};
}

std::optional<FrameCheckpoint> FrameRuntime::checkpoint() const {
    if(updating_ || !checkpoint_ready_ || !session_.execution().initialized || session_.execution().faulted)return std::nullopt;
    return FrameCheckpoint{bus_.snapshot(),session_.snapshot(),devices_.snapshot(),survey_.snapshot(),overworld_.snapshot(),generated_,maze_run_progress_,maze_run_selection_,
        audio_presentation_ ? audio_presentation_->snapshot() : nullptr};
}

bool FrameRuntime::restore(const FrameCheckpoint& state) {
    if(state.audio_presentation && !state.audio_presentation->valid())return false;
    if(updating_ || !state.session.execution.initialized || state.session.execution.faulted || !decomp::valid_enemy_damage(state.session.scene) ||
       !decomp::valid_maze_wall_progress(state.session.scene.maze) ||
       !decomp::valid_wide_spawn_progress(state.session.scene.room_code_zero_action.wide_spawns,assets_->actor_spawns()))return false;
    const auto& ground=state.session.scene.sprites.projectiles;
    const auto& flight=state.session.scene.sprites.flight;
    if(!state.valid_maze_run() || !ground.valid() || (ground.active() && !assets_->rooms().room(ground.room)) ||
        !flight.valid() || (flight.active() && !assets_->rooms().room(flight.room)))return false;
    // The temporary bus validates memory without touching any device. Device
    // restore is itself transactional; after it succeeds all remaining commits
    // are nonthrowing assignments of already validated values.
    auto exploration=state.generated_maze ? MazeSurvey(std::make_shared<const MazeLayoutCatalog>(state.generated_maze->scenario()->world_data())) :
        MazeSurvey(std::make_shared<const MazeLayoutCatalog>(*original_assets_));
    if(!state.generated_maze && (state.session.scene.maze.scenario_portal || state.session.scene.maze.scenario_completed))return false;
    if(state.generated_maze && state.generated_maze->scenario()->world().selectors()!=assets_->maze_world().selectors())return false;
    if(state.generated_maze && state.session.scene.maze.scenario_portal && !state.generated_maze->scenario()->portal(*state.session.scene.maze.scenario_portal))return false;
    if(!exploration.restore_snapshot(state.maze_exploration))return false;
    // An active map must describe this checkpoint's actual semantic maze pose.
    // Old saves have no map, and inactive maps may retain a departed floor.
    if(!exploration.matches_context(state.session.scene.opening.prg_bank_shadow==4 &&
        state.session.scene.phase_state.phase==GameplayPhase::BankFourHandoff,state.session.scene.maze))return false;
    auto world=overworld_;
    if(!world.restore_snapshot(state.overworld_exploration) || !world.matches_context(state.session.scene))return false;
    auto memory=bus_;
#ifdef GOLGO_NATIVE_FM
    std::unique_ptr<AudioPresentation> presentation;
    if(audio_rendering()!=golgo::host::AudioRendering::Nes || state.audio_presentation) {
        std::string error;
        // Full builds validate even an inactive FM payload. Reduced builds
        // retain the canonical PSG and safely discard the bounded extension.
        const auto mode=audio_rendering()!=golgo::host::AudioRendering::Nes ? audio_rendering() : state.audio_presentation->mode;
        presentation=make_fm_presentation(mode,state.devices.sound.sample_rate,state.session.scene.audio,*assets_,state.audio_presentation.get(),error);
        if(!presentation)return false;
        if(audio_rendering()==golgo::host::AudioRendering::Nes)presentation.reset();
    }
#endif
    if(!memory.restore(state.memory) || !devices_.restore(state.devices))return false;
    bus_.restore(state.memory);session_.restore(state.session);
    generated_=state.generated_maze;maze_run_progress_=state.maze_run_progress;maze_run_selection_=state.maze_run_selection;
    bus_.set_maze_scenario(generated_ ? generated_->scenario() : nullptr);bus_.set_maze_run_challenge(maze_run_selection_ && maze_run_selection_->challenge);
    survey_=std::move(exploration);
    overworld_=std::move(world);
#ifdef GOLGO_NATIVE_FM
    audio_presentation_=std::move(presentation);
#endif
    devices_.set_audio_presentation(audio_presentation_.get());
    bus_.clear_gameplay_events();
    checkpoint_ready_=true;
    return true;
}

bool FrameRuntime::export_save(std::vector<std::uint8_t>& bytes,std::string& error) const {
    error.clear();const auto state=checkpoint();
    if(!state){error="NO COMPLETE NATIVE FRAME";return false;}
    try {auto encoded=encode_checkpoint(*state,original_assets_->identity());bytes=std::move(encoded);return true;}
    catch(const std::runtime_error& e){error=e.what();return false;}
}
bool FrameRuntime::import_save(const std::vector<std::uint8_t>& bytes,std::string& error) {
    error.clear();if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    FrameCheckpoint state;
    // The validated presentation variant shares the original save identity.
    if(!decode_checkpoint(bytes,original_assets_->identity(),state,error))return false;
    // The host negotiated its output rate before loading. Resuming a different
    // rate without resetting that device would change pitch and cadence.
    if(state.devices.sound.sample_rate!=devices_.audio().state().sample_rate){error="AUDIO RATE MISMATCH";return false;}
    if(!restore(state)){error="NATIVE RESTORE REJECTED";return false;}
    return true;
}

} // namespace golgo13::native
