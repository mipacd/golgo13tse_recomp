#include "edge_fill.hpp"
#include "background_column.hpp"
#include "scenery_frame.hpp"
#include "wide_actors.hpp"
#include "wide_flight.hpp"
#include "cyc_project_video.h"
#include "hw_internal.h"
#include "mod_savestate.h"
#include "cyc_mod.h"
#include <array>
#include <cstring>
#include <cstdlib>
#include <vector>

namespace golgo::host {
namespace {
class CartridgeBackground final : public BackgroundReader {
public:
    bool read(unsigned bank,std::uint16_t address,std::uint8_t& value) const override {
        if (address < 0x2000) { value = hw.ram[address&0x7FF]; return true; }
        if (address < 0x8000) return false;
        if (address >= 0xC000) bank = 7;
        const auto offset = bank*16384+(address&0x3FFF);
        if (!hw_cart.prg || offset >= hw_cart.prg_len) return false;
        value = hw_cart.prg[offset]; return true;
    }
} background_reader;
class EdgeCapture {
public:
    bool active = false;
    bool fill = true;
    AspectRatio aspect = AspectRatio::Native;
    std::uint8_t frame_bank = 0;
    bool frame_dialogue = false;
    struct State {
        std::array<std::uint16_t,256*240> pixels{};
        std::array<std::uint8_t,4> pipe{};
        std::array<std::uint8_t,8> mask{};
        std::array<std::uint8_t,4> hud_pipe{};
        std::array<std::uint16_t,256*48> hud{};
        bool ready = false, started = false;
    } state;
    SceneryFrame scenery;
    std::vector<std::uint32_t> picture;
    BackgroundColumn column;
    int cached_column = -1;
    unsigned cached_format = 0;

    bool side_dialogue() const {
        return frame_dialogue;
    }
    void begin_frame() {
        frame_bank=hw.ram[0xFB];
        // $0402 selects bank-three encounter/nametable routes; $0403 is
        // the return bank. Only overlays belonging to a scrolling room
        // retain its view. Phase-seven cutscenes and other modes stay native.
        // Freeze the classification for this picture, including the frame
        // where the script clears its route and returns to gameplay.
        frame_dialogue=frame_bank==3 && hw.ram[0x403]==0 &&
            (hw.ram[0x402]==1 || hw.ram[0x402]==2) &&
            hw.ram[0x14]>=3 && hw.ram[0x14]<=5;
    }

    void capture_row() {
        auto& row = scenery.rows[ppu.scanline];
        const bool dialogue=side_dialogue();
        // Bank three rotates/copies the native nametable and may replace CHR
        // for text. Retain the last room scenery, camera and actor plane in
        // the added area while the live native picture shows the dialogue.
        if (dialogue && row.sidescroll()) return;
        row = {};
        // The sound tick temporarily maps bank five during visible lines.
        // Classify the gameplay bank at the host frame boundary instead.
        row.phase = hw.ram[0x14]; row.program_bank = dialogue ? 0 : frame_bank;
        if (!row.sidescroll()) return;
        const auto& line = cyc_frame_lines()[ppu.scanline];
        const unsigned x6 = ((line.v>>5)&32) | (line.v&31);
        const unsigned fine = ((((x6-2)&63)*8) | line.fine_x)&255;
        const int delta = static_cast<int>((fine-hw.ram[0x19]+128)&255)-128;
        row.camera = static_cast<std::uint16_t>(hw.ram[0x18]*256+hw.ram[0x19]+(dialogue ? 0 : delta));
        row.vertical = static_cast<std::uint16_t>(((line.v>>5)&31)*8+((line.v>>12)&7));
        row.control = line.ctrl; row.mask = line.mask;
        if (!dialogue) capture_wide_actor_row(ppu.scanline,row.camera);
        std::memcpy(row.source.parameters.data(),hw.ram+0x160,32);
        row.source.descriptor_family = hw.ram[0x111]; row.source.tile_family = hw.ram[0x112];
        const auto record = static_cast<std::uint16_t>(hw.ram[0x2C] | hw.ram[0x2D]<<8);
        std::uint8_t extent = 0;
        if (background_reader.read(0,static_cast<std::uint16_t>(record+2),extent))
            row.world_width = static_cast<std::uint16_t>(((extent&15)+1)*256);
        std::memcpy(row.palette.data(),ppu.palette,16);
        for (unsigned tile=0;tile<256;++tile) {
            const auto pattern = static_cast<std::uint16_t>((line.ctrl&16 ? 0x1000 : 0)+tile*16+(row.vertical&7));
            const auto low = hw_cart_chr_index(pattern), high = hw_cart_chr_index(pattern+8);
            if (hw_cart.chr && low<hw_cart.chr_len && high<hw_cart.chr_len) {
                row.patterns[tile*2] = hw_cart.chr[low]; row.patterns[tile*2+1] = hw_cart.chr[high];
            }
        }
    }

    std::uint8_t incoming_background(unsigned format,std::uint8_t original,bool complete_strip=false) {
        // Dialogue owns the live nametable; do not decode room columns over
        // its border/text from the room's ordinary streaming rules.
        if (format==1 && side_dialogue()) return original;
        const auto phase = hw.ram[0x14];
        if (format == 1 ? phase < 3 || phase > 5 : phase < 0x10 || phase > 0x13) return original;
        const auto& line = cyc_frame_lines()[ppu.scanline];
        const unsigned x6 = ((line.v>>5)&32) | (line.v&31);
        const unsigned fine = ((((x6-2)&63)*8) | line.fine_x)&255;
        const unsigned within_band = fine&15;
        const unsigned screen_x = ppu.dot-1;
        // The two-column upload is safe only because both ends are clipped.
        // Before the upload, the right end still contains outgoing tiles;
        // afterwards, the left end already contains incoming tiles. Decode
        // only those pixels, preserving dynamic nametable edits elsewhere.
        const bool stale_right = within_band && within_band<=8 && screen_x>=256-within_band;
        // Direction changes can leave the previous upload in flight on either
        // half of a band. The whole clipped left strip uses its world column.
        const bool stale_left = screen_x<8;
        if (!complete_strip && !stale_right && !stale_left) return original;
        int delta = static_cast<int>((fine-hw.ram[0x19]+128)&255)-128;
        const int camera = (hw.ram[0x18]*256+hw.ram[0x19]+delta)&65535;
        const unsigned world_x = camera+screen_x;
        const unsigned world_column = world_x/16;
        if (cached_column != static_cast<int>(world_column) || cached_format != format) {
            BackgroundSource source;
            source.format = format == 2 ? BackgroundFormat::PanZoom : BackgroundFormat::Room;
            std::memcpy(source.parameters.data(),hw.ram+0x160,32);
            source.stream = static_cast<std::uint16_t>(hw.ram[0x2C] | hw.ram[0x2D]<<8);
            source.descriptor_family = hw.ram[0x111]; source.tile_family = hw.ram[0x112];
            if (!decode_background_column(background_reader,source,world_column,column)) return original;
            cached_column = static_cast<int>(world_column); cached_format = format;
        }
        const unsigned y = ((line.v>>5)&31)*8+((line.v>>12)&7);
        if (y >= 240 || !(line.mask&8)) return original;
        const auto tile = column.tiles[(world_x>>3)&1][y>>3];
        const auto pattern = static_cast<std::uint16_t>((line.ctrl&16 ? 0x1000 : 0)+tile*16+(y&7));
        const auto low = hw_cart_chr_index(pattern), high = hw_cart_chr_index(pattern+8);
        if (!hw_cart.chr || low >= hw_cart.chr_len || high >= hw_cart.chr_len) return original;
        const unsigned bit = 7-(world_x&7);
        const auto color = ((hw_cart.chr[low]>>bit)&1) | (((hw_cart.chr[high]>>bit)&1)<<1);
        return color ? static_cast<std::uint8_t>(column.palettes[y>>4]*4+color) : 0;
    }

    void sprite(unsigned unit) {
        if (!active || cyc_mod_isolated()) return;
        // Original masks: F7 in scrolling scenes, FC in pan/zoom. Verify
        // location, attributes, opaque row and black palette as well as tile.
        const bool wide_mask = aspect!=AspectRatio::Native && frame_bank==0 &&
            hw.ram[0x14]>=3 && hw.ram[0x14]<=5 && ppu.load_tile==0xF7;
        bool mask = ppu.spr_x[unit] == 248 && ppu.spr_attr[unit] == 3 &&
            (ppu.load_tile == 0xF7 || ppu.load_tile == 0xFC) &&
            (wide_mask || (ppu.spr_lo[unit] | ppu.spr_hi[unit]) == 255);
        for (unsigned bit = 0; mask && !wide_mask && bit < 8; ++bit) {
            const auto color = ((ppu.spr_lo[unit] >> bit)&1) | (((ppu.spr_hi[unit] >> bit)&1)<<1);
            mask = hw_palette_argb[ppu.palette[28+color]&63] == 0xFF000000u;
        }
        state.mask[unit] = mask ? (ppu.load_tile == 0xFC ? 2 : 1) : 0;
        if (wide_flight_picture()) {
            for (unsigned offset=0x38;offset<0x4C;offset+=4)
                if (ppu.oam[offset+1]==ppu.load_tile && (ppu.oam[offset+2]&0xE3)==ppu.spr_attr[unit] &&
                    ppu.oam[offset+3]==ppu.spr_x[unit] &&
                    static_cast<unsigned>((ppu.scanline-ppu.oam[offset])&255)==ppu.sprite_row)
                    state.mask[unit]|=8;
        }
        // The HUD occupies the last eight hardware OAM entries. Identify the
        // fetched unit by all sprite fields rather than by glyph tile alone.
        if ((frame_bank==0 || side_dialogue()) && hw.ram[0x14]>=3 && hw.ram[0x14]<=5 && ppu.scanline<48) {
            for (unsigned offset=0xE0;offset<0x100;offset+=4) {
                if (ppu.oam[offset+1]==ppu.load_tile &&
                    (ppu.oam[offset+2]&0xE3)==ppu.spr_attr[unit] &&
                    ppu.oam[offset+3]==ppu.spr_x[unit] &&
                    static_cast<unsigned>((ppu.scanline-ppu.oam[offset])&255)==ppu.sprite_row)
                    state.mask[unit] |= 4;
            }
        }
    }

    void pixel(std::uint8_t background, std::uint8_t original, bool sprites) {
        if (!active || cyc_mod_isolated()) return;
        if (ppu.dot == 1) capture_row();
        auto address = original;
        state.hud_pipe[0] = 0;
        bool hidden = false;
        // Recover the live shifter output suppressed by PPUMASK's left-edge
        // clipping. This observes the same fetched tiles and sprite units;
        // the guest's clipping flags and sprite-zero collision stay intact.
        const bool left = ppu.dot <= 8 && (frame_bank==0 || side_dialogue()) && hw.ram[0x14]>=3 && hw.ram[0x14]<=5;
        const bool right = ppu.dot>=225 && aspect!=AspectRatio::Native && frame_bank==0 &&
            hw.ram[0x14]>=3 && hw.ram[0x14]<=5;
        if (right && ppu.show_bg) {
            // Repair the full incoming upload area, including tiles before
            // the old mask. Fine-scroll heuristics cover only the last eight
            // pixels and can leave part of a delayed/reversed column visible.
            background=incoming_background(1,background,true);
            address=background; hidden=true;
        }
        if (left && ppu.show_bg && !ppu.show_bg8) {
            const unsigned fx = ppu.fine_x;
            const unsigned color = ((ppu.bg_lo>>(15-fx))&1) | (((ppu.bg_hi>>(15-fx))&1)<<1);
            const unsigned palette = ((ppu.attr_lo>>(7-fx))&1) | (((ppu.attr_hi>>(7-fx))&1)<<1);
            background = static_cast<std::uint8_t>(color ? palette*4+color : 0);
            background = incoming_background(1,background);
            address = background; hidden = true;
        }
        if (((left && (!ppu.show_spr8 || hidden)) || (right && ppu.dot<249)) && sprites) {
            hidden = true;
            for (unsigned i=0;i<8;++i) {
                if (ppu.spr_x[i] && !ppu.skipped_dot) continue;
                const unsigned color = (ppu.spr_lo[i]>>7) | ((ppu.spr_hi[i]>>7)<<1);
                if (!color) continue;
                address = (background&3) && (ppu.spr_attr[i]&0x20) ? background :
                    static_cast<std::uint8_t>(16+(ppu.spr_attr[i]&3)*4+color);
                break;
            }
        }
        if (sprites && ppu.dot >= 249) {
            bool remaining_sprite = false;
            for (unsigned i = 0; i < 8; ++i) {
                if (ppu.spr_x[i] && !ppu.skipped_dot) continue;
                const auto color = (ppu.spr_lo[i] >> 7) | ((ppu.spr_hi[i] >> 7)<<1);
                if (!color) continue;
                if (state.mask[i]&3) {
                    if (!hidden) background = incoming_background(state.mask[i]&3,background);
                    hidden = true; continue;
                }
                if (hidden) address = (background&3) && (ppu.spr_attr[i]&0x20) ? background :
                    static_cast<std::uint8_t>(16 + (ppu.spr_attr[i]&3)*4 + color);
                remaining_sprite = true;
                break;
            }
            // With no remaining sprite, reveal the real background fetch.
            if (hidden && !remaining_sprite) address = background;
        }
        bool player_removed=false;
        if (sprites && ((ppu.scanline<48 && ppu.dot>8 && ppu.dot<249) || wide_flight_picture())) {
            bool removed = false;
            for (unsigned i=0;i<8;++i) {
                if (ppu.spr_x[i] && !ppu.skipped_dot) continue;
                const unsigned color = (ppu.spr_lo[i]>>7) | ((ppu.spr_hi[i]>>7)<<1);
                if (!color) continue;
                if (state.mask[i]&8) {
                    removed=true; player_removed=true; address=background; continue;
                }
                if (state.mask[i]&4) {
                    if (!removed && (!(background&3) || !(ppu.spr_attr[i]&0x20))) {
                        const auto index = 16+(ppu.spr_attr[i]&3)*4+color;
                        state.hud_pipe[0] = static_cast<std::uint8_t>((ppu.palette[index]&63)|0x40);
                    }
                    removed = true; address = background; continue;
                }
                if (removed) address = (background&3) && (ppu.spr_attr[i]&0x20) ? background :
                    static_cast<std::uint8_t>(16+(ppu.spr_attr[i]&3)*4+color);
                break;
            }
        }
        state.pipe[0] = static_cast<std::uint8_t>((ppu.palette[address]&63) |
            (hidden && address != original ? 0x40 : 0) | (player_removed ? 0x80 : 0));
    }

    void shift() {
        if (!active || cyc_mod_isolated()) return;
        for (unsigned i = 3; i; --i) { state.pipe[i] = state.pipe[i-1]; state.hud_pipe[i] = state.hud_pipe[i-1]; }
    }
    void blank(std::uint8_t color) {
        if (!active || cyc_mod_isolated()) return;
        if (ppu.dot == 1) capture_row();
        state.pipe[0] = color;
        state.hud_pipe[0] = 0;
    }
    void output(unsigned pixel, unsigned emphasis, bool grey) {
        if (!active || cyc_mod_isolated()) return;
        if (pixel == 0) { state.started = true; cached_column = -1; }
        auto value = state.pipe[3]&63;
        if (grey) value &= 0x30;
        state.pixels[pixel] = static_cast<std::uint16_t>(value | emphasis<<6 |
            ((state.pipe[3]&0x40) ? 0x200 : 0) | (((state.hud_pipe[3]&0x40) || (state.pipe[3]&0x80)) ? 0x400 : 0));
        if (pixel<state.hud.size()) {
            auto hud = state.hud_pipe[3]&63;
            if (grey) hud &= 0x30;
            state.hud[pixel] = static_cast<std::uint16_t>(hud | emphasis<<6 | ((state.hud_pipe[3]&0x40) ? 0x200 : 0));
        }
        if (pixel == state.pixels.size()-1 && state.started) state.ready = true;
    }

    static constexpr int old_bytes = 18+256*240*2;
    static constexpr int previous_bytes = old_bytes+SceneryFrame::bytes;
    static constexpr int bytes = previous_bytes+4+256*48*2;
    int save(std::uint8_t* out, int capacity) const {
        if (!active) return 0;
        if (capacity < bytes) return -1;
        std::memcpy(out,"GE05",4); out[4] = state.ready; out[5] = state.started;
        std::memcpy(out+6,state.pipe.data(),4); std::memcpy(out+10,state.mask.data(),8);
        std::memcpy(out+18,state.pixels.data(),state.pixels.size()*2);
        scenery.save(out+old_bytes);
        std::memcpy(out+previous_bytes,state.hud_pipe.data(),4);
        std::memcpy(out+previous_bytes+4,state.hud.data(),state.hud.size()*2);
        return bytes;
    }
    static int validate(const std::uint8_t* data, int length) {
        if (length == 0) return 1; // Older/headless saves have no presentation record.
        if (!data || (length != bytes && length != previous_bytes && length != old_bytes) || data[4]>1 || data[5]>1) return 0;
        if (length == bytes ? (std::memcmp(data,"GE05",4) && std::memcmp(data,"GE04",4)) || !SceneryFrame::validate(data+old_bytes) :
            length == previous_bytes ? std::memcmp(data,"GE03",4) || !SceneryFrame::validate(data+old_bytes) :
            std::memcmp(data,"GE01",4) && std::memcmp(data,"GE02",4)) return 0;
        for (unsigned i = 6; i < 10; ++i) if (std::memcmp(data,"GE05",4) && data[i]>127) return 0;
        for (unsigned i = 10; i < 18; ++i) if (data[i]>(std::memcmp(data,"GE05",4) ? 6 : 14) || (data[i]&3)==3) return 0;
        for (unsigned i = 18; i < old_bytes; i += 2) {
            std::uint16_t value; std::memcpy(&value,data+i,2);
            if (value > 2047) return 0;
        }
        if (length==bytes) {
            for (unsigned i=previous_bytes;i<previous_bytes+4;++i) if (data[i]>127) return 0;
            for (unsigned i=previous_bytes+4;i<bytes;i+=2) {
                std::uint16_t value; std::memcpy(&value,data+i,2);
                if (value>1023) return 0;
            }
        }
        return 1;
    }
    int load(const std::uint8_t* data, int length) {
        if (!validate(data,length)) return 0;
        cached_column = -1;
        scenery = {};
        if (!length) { state = {}; return 1; }
        state.ready = data[4] && length == bytes; state.started = data[5];
        std::memcpy(state.pipe.data(),data+6,4); std::memcpy(state.mask.data(),data+10,8);
        std::memcpy(state.pixels.data(),data+18,state.pixels.size()*2);
        state.hud_pipe = {}; state.hud = {};
        if (length >= previous_bytes) scenery.load(data+old_bytes);
        if (length == bytes) {
            std::memcpy(state.hud_pipe.data(),data+previous_bytes,4);
            std::memcpy(state.hud.data(),data+previous_bytes+4,state.hud.size()*2);
        }
        return 1;
    }
} capture;
int save(std::uint8_t* out,int capacity) { return capture.save(out,capacity); }
int load(const std::uint8_t* data,int length) { return capture.load(data,length); }
struct RegisterCapture {
    RegisterCapture() {
        if (!nes_mod_register_savestate_hook("golgo.edge-fill",save,load) ||
            !nes_mod_register_savestate_validator("golgo.edge-fill",EdgeCapture::validate)) std::abort();
    }
} registration;
}
void initialize_edge_capture() { capture.state = {}; capture.scenery = {}; capture.cached_column = -1; capture.active = true; reset_wide_actors(); }
void begin_screen_frame() { capture.begin_frame(); begin_wide_actor_frame(); }
void set_screen_fill(bool value) { capture.fill = value; }
bool screen_fill_enabled() { return capture.fill; }
void set_aspect_ratio(AspectRatio value) { capture.aspect = value; enable_wide_actors(value!=AspectRatio::Native); }
AspectRatio aspect_ratio() { return capture.aspect; }
ScreenLayout current_screen_layout() {
    const auto& row = capture.scenery.rows[64];
    return screen_layout(capture.aspect,capture.state.ready && row.sidescroll(),row.camera,
        scenery_view_width(row.phase,hw.ram[0x17],row.world_width),row.phase==4);
}
const std::uint32_t* present_screen(const std::uint32_t* original,int& width,int height) {
    if (!capture.active || width < 256 || height != 240) return original;
    const auto layout = current_screen_layout();
    if (!capture.fill && layout.width == 256 && width == 256) return original;
    const int source_origin = (width-256)/2;
    const int source_width = width;
    width = layout.width;
    capture.picture.assign(width*height,0xFF000000u);
    SceneryRenderer scenery(background_reader);
    for (int y=0;y<240;++y) {
        auto* output = capture.picture.data()+y*width;
        std::array<bool,560> opaque{};
        if (layout.extended) {
            scenery.paint(capture.scenery.rows[y],layout.native_x,width,output,hw_palette_argb,opaque.data());
        }
        const int first=std::max(0,-layout.native_x);
        const int end=std::min(256,width-layout.native_x);
        if (end>first) std::copy_n(original+y*source_width+source_origin+first,end-first,output+layout.native_x+first);
        if (!capture.state.ready) continue;
        for (int x=first;x<end;++x) {
            const auto value = capture.state.pixels[y*256+x];
            if ((capture.fill && (value&0x200)) || (layout.extended && (value&0x400)))
                output[layout.native_x+x] = hw_palette_argb[value&511];
        }
        if (layout.extended) {
            const auto* background = cyc_frame_bg_opaque()+y*256;
            for (int x=first;x<end;++x) opaque[layout.native_x+x] = background[x]!=0;
            present_wide_actor_row(y,layout.native_x,width,opaque.data(),output);
        }
    }
    if (layout.extended && capture.state.ready) {
        for (unsigned y=0;y<48;++y) for (unsigned x=0;x<256;++x) {
            const auto value = capture.state.hud[y*256+x];
            if (value&0x200) capture.picture[y*width+x] = hw_palette_argb[value&511];
        }
    }
    return capture.picture.data();
}
}

extern "C" void cyc_project_video_sprite(unsigned unit) { golgo::host::capture.sprite(unit); }
extern "C" void cyc_project_video_pixel(std::uint8_t bg,std::uint8_t original,bool sprites) { golgo::host::capture.pixel(bg,original,sprites); }
extern "C" void cyc_project_video_shift() { golgo::host::capture.shift(); }
extern "C" void cyc_project_video_blank(std::uint8_t color) { golgo::host::capture.blank(color); }
extern "C" void cyc_project_video_output(unsigned pixel,unsigned emphasis,bool grey) { golgo::host::capture.output(pixel,emphasis,grey); }
