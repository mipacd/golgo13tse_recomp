#include "cyc_fm_audio.hpp"
#include "cyc_audio_policy.h"
#include "cyc_core.h"
#include "hw_internal.h"
#include "mod_savestate.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
namespace golgo::host {
namespace {
FmMusicRenderer synth;
AudioRendering selected=AudioRendering::Nes;
unsigned sample_rate=48000;
std::uint8_t low_effect_mask=0;
unsigned peak=0;
std::uint64_t driver_ticks=0;
void refresh_effect_mix() {
 unsigned mask=selected==AudioRendering::Nes ? 15 : 0;
 if(selected!=AudioRendering::Nes) for(unsigned ch=0;ch<4;++ch)
  if((hw.ram[0x760+24*ch]&1) || ((low_effect_mask&(1u<<ch)) && (hw.ram[0x700+24*ch]&1))) mask|=1u<<ch;
 cyc_audio_set_mix_mask(mask);
}
std::uint8_t rom(unsigned at) {return hw_cart.prg[5*16384+(at&0x3fff)];}
std::uint8_t infer_cue() {
 if(!hw_cart.prg || hw_cart.prg_len<6*16384) return 0;
 unsigned best=~0u;std::uint8_t found=0;
 for(unsigned command=1;command<=0x45;++command) {
  const unsigned entry=0xa5a6+2*(command-1),descriptor=rom(entry)+256u*rom(entry+1);
  unsigned score=0,matched=0;
  for(unsigned i=0;i<8;++i) {
   const unsigned voice=rom(descriptor+3*i);if(voice>=8) break;if(voice>=2 || !(hw.ram[0x700+24*voice]&1)) continue;
   const unsigned start=rom(descriptor+3*i+1)+256u*rom(descriptor+3*i+2),live=hw.ram[0x703+24*voice]+256u*hw.ram[0x704+24*voice];
   score+=live>=start ? live-start : 65536u+start-live;++matched;
  }
  if(matched==2 && score<best) {best=score;found=static_cast<std::uint8_t>(command);}
 }
 return found;
}
std::int16_t sample(std::int16_t native) {
 if(selected==AudioRendering::Nes) return native;
 const auto value=synth.sample();peak=std::max(peak,static_cast<unsigned>(std::abs(int(value))));
 return static_cast<std::int16_t>(std::clamp(int(native)+int(value),-32768,32767));
}
int save(std::uint8_t* output,int capacity) {
 const auto data=synth.serialize();if(capacity<0 || data.size()+1>static_cast<unsigned>(capacity)) return -1;
 output[0]=low_effect_mask;std::memcpy(output+1,data.data(),data.size());return static_cast<int>(data.size()+1);
}
int validate(const std::uint8_t* data,int length) {FmMusicRenderer candidate;candidate.configure(selected,sample_rate);return !length || (length>1 && (data[0]&~12)==0 && candidate.restore(data+1,length-1));}
int load(const std::uint8_t* data,int length) {if(!length) {synth.reset();synth.cue(infer_cue());low_effect_mask=0;refresh_effect_mix();return 1;}if(length<=1 || !synth.restore(data+1,length-1)) return 0;low_effect_mask=data[0];refresh_effect_mix();return 1;}
struct Registration {Registration(){if(!nes_mod_register_savestate_hook("golgo.fm-audio",save,load) || !nes_mod_register_savestate_validator("golgo.fm-audio",validate)) std::abort();}} registration;
}
void set_audio_rendering(AudioRendering mode) {selected=mode;peak=0;driver_ticks=0;synth.configure(mode,sample_rate);refresh_effect_mix();}
AudioRendering audio_rendering() {return selected;}
void configure_fm_audio(unsigned rate) {sample_rate=rate;synth.configure(selected,rate);}
void initialize_fm_audio() {cyc_audio_set_sample_policy(sample);}
void shutdown_fm_audio() {cyc_audio_set_sample_policy(nullptr);cyc_audio_set_mix_mask(15);}
std::uint64_t fm_generated_samples() {return synth.generated();}
unsigned fm_peak() {return peak;}
std::uint64_t fm_driver_ticks() {return driver_ticks;}
void observe_fm_audio(unsigned pc,unsigned address,unsigned value) {
 if(hw.ram[0xfb]!=5 || !hw_cart.prg || hw_cart.prg_len<6*16384) return;
 // $A046 reads the untouched command byte before descriptor dispatch.
 if(pc==0xa046 && address>=0x6e1 && address<0x700 && value && value<=0x45) {
  const unsigned entry=0xa5a6+2*(value-1),descriptor=rom(entry)+256u*rom(entry+1);
  bool music=false;unsigned voices=0;
  for(unsigned i=0;i<8;++i) {const auto voice=rom(descriptor+3*i);if(voice>=8) break;voices|=1u<<voice;music=music || voice<2;}
  if(music) {synth.cue(value);low_effect_mask&=static_cast<std::uint8_t>(~voices);}
  else low_effect_mask|=static_cast<std::uint8_t>(voices&12);
 }
 if(pc!=0xa3c7 || address!=0xf5 || selected==AudioRendering::Nes) return;
 ++driver_ticks;
 std::array<MusicVoice,4> voices{};unsigned effects=0;
 for(unsigned ch=0;ch<4;++ch) {
  const auto* record=hw.ram+0x700+24*ch;
  voices[ch]={(record[0]&1)!=0,static_cast<std::uint8_t>(record[15]&15),record[1],
      static_cast<std::uint16_t>(record[17]|((record[18]&7)<<8)),static_cast<std::uint16_t>(record[3]|(record[4]<<8))};
  if(hw.ram[0x760+24*ch]&1) effects|=1u<<ch;
  // Some effects also use lower voices 2/3. Keep those on the original
  // APU instead of treating every lower-voice command as a musical part.
  if(low_effect_mask&(1u<<ch)) {
   if(record[0]&1) {effects|=1u<<ch;voices[ch].active=false;}
   else low_effect_mask&=static_cast<std::uint8_t>(~(1u<<ch));
  }
 }
 cyc_audio_set_mix_mask(effects);synth.voices(voices,cyc_cpu_hz());
}
}
