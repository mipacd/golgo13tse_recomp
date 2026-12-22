#include "fm_music.hpp"
#include "fm_tone_filter.hpp"
#include "ymfm_opn.h"
#include "ymfm_opl.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace golgo::host {
namespace {
// Authored FM instrument bank. These are multi-operator patches, not alternate
// NES oscillator shapes. Roles are selected separately for each music cue.
enum Instrument {Piano,Brass,Bell,Guitar,Bass,Reed,Organ,Drums};
struct Patch {unsigned algorithm,feedback;std::array<unsigned,4> ratio,level,attack;unsigned decay,sustain,release;};
constexpr Patch patches[]={
 {4,3,{1,3,1,1},{30,8,40,12},{31,31,31,31},10,6,6}, // electric piano
 {4,5,{1,1,2,1},{25,8,35,10},{24,28,22,28},7,3,7}, // brass
 {4,2,{1,7,1,3},{20,7,35,12},{31,31,31,31},8,9,5}, // bell
 {0,4,{1,3,1,1},{30,38,28,6},{31,31,31,31},12,8,6},// plucked guitar
 {0,4,{1,1,1,1},{35,45,28,6},{31,31,31,31},8,3,7}, // bass
 {0,3,{1,1,2,1},{40,45,30,7},{23,24,22,28},5,3,7}, // reed
 {7,1,{1,2,3,1},{18,24,28,12},{31,31,31,31},0,0,6},// organ
 {0,7,{1,7,3,1},{12,20,8,5},{31,31,31,31},20,12,10}// percussion
};
using Arrangement=std::array<unsigned,4>;
Arrangement arrangement(unsigned cue) {
 // Explicit voicings for the ROM's musical descriptor IDs. Brief stingers
 // use mallets/plucks; sustained themes use brass/reeds or electric piano.
 switch(cue) {
 case 1:case 4:case 10:case 43:return {Brass,Reed,Bass,Drums};
 case 2:case 5:case 8:case 47:case 48:case 49:return {Bell,Piano,Bass,Drums};
 case 3:case 9:case 31:case 33:case 45:return {Guitar,Brass,Bass,Drums};
 case 6:case 7:case 11:case 30:case 32:case 46:return {Piano,Reed,Bass,Drums};
 case 12:case 19:case 20:case 21:case 23:case 28:case 66:return {Organ,Bell,Bass,Drums};
 case 34:case 35:case 44:return {Reed,Guitar,Bass,Drums};
 default:return {Piano,Guitar,Bass,Drums};
 }
}
constexpr unsigned ym_clock=7670454,opl_clock=14318180;
bool carrier(const Patch& patch,unsigned op) {
 return op==3 || patch.algorithm==7 || (patch.algorithm==4 && op==1);
}
void filter_state(ymfm::ymfm_saved_state& state,double& value) {
 // Store the double's bits as two little-endian words, independent of host
 // byte order. ymfm's register-state helper only provides integer overloads.
 static_assert(sizeof(double)==8,"FM filter snapshots require 64-bit doubles");
 std::uint64_t bits=0;std::memcpy(&bits,&value,sizeof(bits));
 std::uint32_t low=static_cast<std::uint32_t>(bits),high=static_cast<std::uint32_t>(bits>>32);
 state.save_restore(low);state.save_restore(high);
 if(!state.saving()) {bits=low|(std::uint64_t(high)<<32);std::memcpy(&value,&bits,sizeof(value));}
}
}
struct FmMusicRenderer::Impl {
 ymfm::ymfm_interface ym_interface,opl_interface;
 ymfm::ym2612 ym{ym_interface};ymfm::ymf262 opl{opl_interface};
 AudioRendering mode=AudioRendering::Nes;unsigned rate=48000,phase=0,cue_id=0;
 int previous_sample=0,next_sample=0,dc_q8=0;
 FmToneFilter tone_filter;
 std::uint64_t count=0;
 std::array<MusicVoice,4> last{};
 std::array<unsigned,4> instruments{};
 void write(unsigned reg,unsigned value) {
  if(mode==AudioRendering::Ym2612) {ym.write(reg&256 ? 2 : 0,reg&255);ym.write(reg&256 ? 3 : 1,value);}
  else {opl.write(reg&256 ? 2 : 0,reg&255);opl.write(reg&256 ? 3 : 1,value);}
 }
 unsigned ym_channel(unsigned ch) {return ch<3 ? ch : ch+1;}
 unsigned ym_reg(unsigned ch,unsigned reg) {return (ch>=3 ? 256 : 0)+reg+ch%3;}
 void key(unsigned ch,bool on) {
  if(mode==AudioRendering::Ym2612) write(0x28,(on ? 0xf0 : 0)|ym_channel(ch));
  else { // The OPL key-on bit is applied with frequency below.
   if(!on) write(0xb0+ch,0);}
 }
 void patch(unsigned ch,unsigned instrument) {
  const auto& p=patches[instrument];instruments[ch]=instrument;
  if(mode==AudioRendering::Ym2612) {
   write(ym_reg(ch,0xb0),(p.feedback<<3)|p.algorithm);write(ym_reg(ch,0xb4),0xc0);
   constexpr unsigned offsets[]{0,8,4,12};
   for(unsigned i=0;i<4;++i) {
    const unsigned offset=offsets[i];write(ym_reg(ch,0x30+offset),p.ratio[i]);write(ym_reg(ch,0x40+offset),p.level[i]);
    // The ROM already supplies the amplitude envelope. Keep carriers held
    // until its volume/key-off changes; a second decay made long notes vanish.
    // Modulator decay still gives the authored instruments their attack color.
    write(ym_reg(ch,0x50+offset),p.attack[i]);write(ym_reg(ch,0x60+offset),carrier(p,i) ? 0 : p.decay);
    write(ym_reg(ch,0x70+offset),0);write(ym_reg(ch,0x80+offset),(p.sustain<<4)|p.release);
   }
  } else {
   constexpr unsigned slots[]{0,1,2,8};const unsigned slot=slots[ch];
   write(0xc0+ch,0x30|(p.feedback<<1)|(instrument==Organ ? 1 : 0));
   for(unsigned op=0;op<2;++op) {
    const unsigned at=slot+3*op;
    // Reduce the four-operator patch to its first modulator and final carrier.
    // Operator 1 is another modulator in serial YM patches, often very quiet.
    const unsigned source=op ? 3 : 0;
    write(0x20+at,0x20|p.ratio[source]);
    write(0x40+at,std::min(63u,p.level[source]));write(0x60+at,(std::min(15u,p.attack[source]/2)<<4)|(op || instrument==Organ ? 0 : std::min(15u,p.decay)));
    write(0x80+at,(p.sustain<<4)|p.release);write(0xe0+at,0);
   }
  }
 }
 void volume(unsigned ch,unsigned value) {
  const auto& p=patches[instruments[ch]];
  // NES software volume is linear amplitude; chip total-level registers use
  // 0.75 dB steps. Linear subtraction here crushed medium-volume parts.
  value=std::min(15u,value);
  const unsigned attenuation=value ? static_cast<unsigned>(std::lround(20.0*std::log10(15.0/value)/.75)) : 127;
  if(mode==AudioRendering::Ym2612) {
   constexpr unsigned offsets[]{0,8,4,12};
   for(unsigned i=0;i<4;++i) if(carrier(p,i)) write(ym_reg(ch,0x40+offsets[i]),std::min(127u,p.level[i]+attenuation));
  } else {
   constexpr unsigned slots[]{0,1,2,8};
   write(0x40+slots[ch]+3,std::min(63u,p.level[3]+attenuation));
   // Additive organ mode makes both operators audible.
   if(instruments[ch]==Organ) write(0x40+slots[ch],std::min(63u,p.level[0]+attenuation));
  }
 }
 void frequency(unsigned ch,double hz,bool on) {
  const double clock=mode==AudioRendering::Ym2612 ? ym_clock/144.0 : opl_clock/288.0;
  const unsigned limit=mode==AudioRendering::Ym2612 ? 2047 : 1023;
  unsigned block=0;double number=hz*1048576.0/clock;
  while(number>limit && block<7) {number*=.5;++block;}
  const unsigned f=static_cast<unsigned>(std::clamp(std::lround(number),0l,static_cast<long>(limit)));
  if(mode==AudioRendering::Ym2612) {write(ym_reg(ch,0xa4),(block<<3)|(f>>8));write(ym_reg(ch,0xa0),f&255);}
  else {write(0xa0+ch,f&255);write(0xb0+ch,(on ? 0x20 : 0)|(block<<2)|(f>>8));}
 }
 int generate() {
  int value=0;
  if(mode==AudioRendering::Ym2612) {ymfm::ym2612::output_data out;ym.generate(&out);value=(out.data[0]+out.data[1])/2;}
  else {ymfm::ymf262::output_data out;opl.generate(&out);value=(out.data[0]+out.data[1]+out.data[2]+out.data[3])/2;}
  return static_cast<int>(std::lround(tone_filter.sample(value)));
 }
 void reset() {
  ym.reset();opl.reset();last={};phase=0;previous_sample=next_sample=dc_q8=0;
  tone_filter.configure(mode==AudioRendering::Ym2612 ? ym.sample_rate(ym_clock) : opl.sample_rate(opl_clock));
  if(mode==AudioRendering::Opl3) write(0x105,1);
  const auto roles=arrangement(cue_id);for(unsigned ch=0;ch<4;++ch) patch(ch,roles[ch]);
 }
};
FmMusicRenderer::FmMusicRenderer():impl_(std::make_unique<Impl>()) {impl_->reset();}
FmMusicRenderer::~FmMusicRenderer()=default;
void FmMusicRenderer::configure(AudioRendering mode,unsigned rate) {impl_->mode=mode;impl_->rate=std::clamp(rate,8000u,192000u);impl_->reset();}
void FmMusicRenderer::reset() {impl_->reset();}
void FmMusicRenderer::cue(std::uint8_t command) {
 auto& p=*impl_;if(p.cue_id==command) return;p.cue_id=command;
 const auto roles=arrangement(command);for(unsigned ch=0;ch<4;++ch) {p.key(ch,false);p.patch(ch,roles[ch]);p.last[ch].active=false;}
}
void FmMusicRenderer::voices(const std::array<MusicVoice,4>& voices,double cpu_hz) {
 auto& p=*impl_;if(p.mode==AudioRendering::Nes) return;
 for(unsigned ch=0;ch<4;++ch) {
  auto voice=voices[ch];const auto old=p.last[ch];
  const bool on=voice.active && voice.volume && (ch==3 || voice.period>=8);
  const bool restart=on && (!old.active || old.stream!=voice.stream || voice.remaining>=old.remaining);
  if(!on || restart) p.key(ch,false);
  const double hz=ch==3 ? ((voice.period&15)<4 ? 1400.0 : (voice.period&15)<10 ? 180.0 : 65.0) : cpu_hz/((ch==2 ? 32.0 : 16.0)*(voice.period+1));
  p.volume(ch,voice.volume);p.frequency(ch,hz,on);
  if(on && restart && p.mode==AudioRendering::Ym2612) p.key(ch,true);
  voice.active=on;p.last[ch]=voice;
 }
}
std::int16_t FmMusicRenderer::sample() {
 auto& p=*impl_;if(p.mode==AudioRendering::Nes) return 0;
 const int value=p.previous_sample+static_cast<int>((p.next_sample-p.previous_sample)*double(p.phase)/p.rate);
 p.phase+=(p.mode==AudioRendering::Ym2612 ? p.ym.sample_rate(ym_clock) : p.opl.sample_rate(opl_clock));
 while(p.phase>=p.rate) {p.phase-=p.rate;p.previous_sample=p.next_sample;p.next_sample=p.generate();}
 // AC coupling removes the YM2612 DAC's idle offset without applying the
 // NES output stage to FM instruments. The ~8 Hz corner preserves bass.
 p.dc_q8+=(value*256-p.dc_q8)/static_cast<int>(std::max(1u,p.rate/50));
 ++p.count;return static_cast<std::int16_t>(std::clamp(value-p.dc_q8/256,-32768,32767));
}
std::uint64_t FmMusicRenderer::generated() const {return impl_->count;}
std::vector<std::uint8_t> FmMusicRenderer::serialize() const {
 auto& p=*impl_;std::vector<std::uint8_t> data;ymfm::ymfm_saved_state state(data,true);
 std::uint32_t magic=0x334d4647,mode=static_cast<unsigned>(p.mode);state.save_restore(magic);state.save_restore(mode);state.save_restore(p.rate);state.save_restore(p.phase);state.save_restore(p.cue_id);
 state.save_restore(p.previous_sample);state.save_restore(p.next_sample);
 state.save_restore(p.dc_q8);
 for(unsigned ch=0;ch<4;++ch) {auto& v=p.last[ch];state.save_restore(v.active);state.save_restore(v.volume);state.save_restore(v.remaining);state.save_restore(v.period);state.save_restore(v.stream);state.save_restore(p.instruments[ch]);}
 p.ym.save_restore(state);p.opl.save_restore(state);
 for(auto& value:p.tone_filter.state()) filter_state(state,value);
 std::uint32_t check=2166136261u;for(auto byte:data) check=(check^byte)*16777619u;
 for(unsigned shift=0;shift<32;shift+=8) data.push_back(static_cast<std::uint8_t>(check>>shift));return data;
}
bool FmMusicRenderer::restore(const std::uint8_t* data,std::size_t length) {
 const auto current_size=serialize().size();
 constexpr auto filter_bytes=sizeof(double)*4;
 if(!data || (length!=current_size && length!=current_size-filter_bytes)) return false;
 std::uint32_t check=2166136261u,stored=0;for(std::size_t i=0;i<length-4;++i) check=(check^data[i])*16777619u;
 for(unsigned i=0;i<4;++i) stored|=std::uint32_t(data[length-4+i])<<(8*i);if(check!=stored) return false;
 std::vector<std::uint8_t> bytes(data,data+length-4);ymfm::ymfm_saved_state state(bytes,false);std::uint32_t magic=0,mode=0,rate=0,phase=0,cue=0;
 state.save_restore(magic);state.save_restore(mode);state.save_restore(rate);state.save_restore(phase);state.save_restore(cue);
 if((magic!=0x314d4647 && magic!=0x324d4647 && magic!=0x334d4647) || mode>2 || rate<8000 || rate>192000 || phase>=rate || cue>255) return false;
 if(length!=(magic==0x334d4647 ? current_size : current_size-filter_bytes)) return false;
 // Chip states are accepted only for the active presentation preference.
 // Another rendering mode loads musical context and rebuilds its own voices.
 auto replacement=std::make_unique<Impl>();replacement->mode=impl_->mode;replacement->rate=impl_->rate;replacement->count=impl_->count;replacement->reset();
 // GFM1 saves contain the old decaying patches. Revoice them on the next
 // driver tick rather than restoring the defective instrument registers.
 auto& p=*replacement;const bool same=magic!=0x314d4647 && mode==static_cast<unsigned>(p.mode) && rate==p.rate;
 if(!same) {p.cue_id=cue;p.reset();impl_.swap(replacement);return true;}
 p.phase=phase;p.cue_id=cue;state.save_restore(p.previous_sample);state.save_restore(p.next_sample);
 state.save_restore(p.dc_q8);
 for(unsigned ch=0;ch<4;++ch) {auto& v=p.last[ch];state.save_restore(v.active);state.save_restore(v.volume);state.save_restore(v.remaining);state.save_restore(v.period);state.save_restore(v.stream);state.save_restore(p.instruments[ch]);if(p.instruments[ch]>Drums) {p.reset();return false;}}
 p.ym.save_restore(state);p.opl.save_restore(state);
 if(magic==0x334d4647) for(auto& value:p.tone_filter.state()) {
  filter_state(state,value);
  if(!std::isfinite(value) || std::abs(value)>1000000) return false;
 }
 impl_.swap(replacement);return true;
}
}
