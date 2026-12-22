#include "../src/host/fm_music.hpp"
#include "../src/host/fm_tone_filter.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>
using namespace golgo::host;
void check(bool ok,const char* why){if(!ok){std::cerr<<why<<'\n';std::exit(1);}}
int main(){
 // Measure the actual time-domain filter at both chip rates: low notes stay
 // intact while piercing 8/12 kHz tones are strongly attenuated.
 for(unsigned rate:{53267u,49715u}) for(unsigned hz:{440u,1000u,3000u,8000u,12000u}) {
  FmToneFilter filter;filter.configure(rate);double input=0,output=0;
  for(unsigned i=0;i<rate;++i) {
   const double value=std::sin(6.283185307179586*hz*i/rate),filtered=filter.sample(value);
   if(i>=rate/2){input+=value*value;output+=filtered*filtered;}
  }
  const double gain=std::sqrt(output/input);
  std::cout<<"filter "<<rate<<" Hz, tone "<<hz<<" Hz, gain "<<gain<<'\n';
  if(hz<=3000) check(gain>.97 && gain<1.01,"FM filter muffles musical passband");
  else check(gain<(hz==8000 ? .085 : .015),"FM filter leaves piercing treble");
 }
 for(auto mode:{AudioRendering::Ym2612,AudioRendering::Opl3}) {
  FmMusicRenderer fm;fm.configure(mode,48000);fm.cue(1);
  std::array<MusicVoice,4> notes{};notes[0]={true,15,60,253,0xa827};fm.voices(notes,1789773);
  std::vector<int> pcm;for(unsigned i=0;i<12000;++i) pcm.push_back(fm.sample());
  const int peak=*std::max_element(pcm.begin(),pcm.end());std::cout<<audio_rendering_label(mode)<<" peak "<<peak<<'\n';check(peak>100,"FM core silent");
  double maximum=-1;int strongest=0;
  for(int hz=420;hz<=460;++hz){double re=0,im=0;for(unsigned n=2000;n<pcm.size();++n){const double angle=6.283185307179586*hz*n/48000;re+=pcm[n]*std::cos(angle);im+=pcm[n]*std::sin(angle);}const double power=re*re+im*im;if(power>maximum){maximum=power;strongest=hz;}}
  std::cout<<"fundamental "<<strongest<<'\n';check(std::abs(strongest-440)<=3,"FM pitch differs from NES note");
  auto saved=fm.serialize();std::vector<std::int16_t> expected;for(unsigned i=0;i<1000;++i)expected.push_back(fm.sample());
  check(fm.restore(saved.data(),saved.size()),"FM restore rejected valid data");for(auto value:expected)check(fm.sample()==value,"FM continuation changed after restore");
  auto bad=saved;bad.back()^=1;const auto before=fm.serialize();check(!fm.restore(bad.data(),bad.size()) && fm.serialize()==before,"corrupt FM save changed state");
  check(!fm.restore(saved.data(),saved.size()-1),"truncated FM save accepted");
  double levels[2]{};
  for(unsigned high=0;high<2;++high) {
   fm.configure(mode,48000);fm.cue(12);notes={};notes[0]={true,15,60,static_cast<std::uint16_t>(high ? 8 : 253),0xa827};
   fm.voices(notes,1789773);
   for(unsigned i=0;i<48000;++i){const double value=fm.sample();if(i>=24000)levels[high]+=value*value;}
   levels[high]=std::sqrt(levels[high]/24000);
  }
  std::cout<<"rendered high-note attenuation "<<levels[1]/levels[0]<<'\n';
  check(levels[1]<levels[0]*.4,"FM chip output bypasses treble filtering");
  notes={};notes[0]={true,15,60,253,0xa827};
  // R32 snapshots retain game progress but must rebuild the old FM patches.
  auto legacy=saved;legacy.erase(legacy.end()-4-sizeof(double)*4,legacy.end()-4);legacy[3]='1';std::uint32_t checksum=2166136261u;
  for(std::size_t i=0;i<legacy.size()-4;++i) checksum=(checksum^legacy[i])*16777619u;
  for(unsigned i=0;i<4;++i) legacy[legacy.size()-4+i]=static_cast<std::uint8_t>(checksum>>(8*i));
  check(fm.restore(legacy.data(),legacy.size()),"legacy FM state rejected");
  fm.voices(notes,1789773);int migrated_peak=0;
  for(unsigned i=0;i<12000;++i) migrated_peak=std::max(migrated_peak,std::abs(int(fm.sample())));
  check(migrated_peak>100,"legacy FM state did not rebuild instruments");
  legacy[3]='2';checksum=2166136261u;
  for(std::size_t i=0;i<legacy.size()-4;++i) checksum=(checksum^legacy[i])*16777619u;
  for(unsigned i=0;i<4;++i) legacy[legacy.size()-4+i]=static_cast<std::uint8_t>(checksum>>(8*i));
  check(fm.restore(legacy.data(),legacy.size()),"R33 FM state rejected");
  fm.reset();for(unsigned i=0;i<48000;++i) fm.sample();check(std::abs(int(fm.sample()))<5,"idle FM DAC offset not removed");
  // Exercise every authored role, including quiet OPL bass/reed/guitar and
  // long held notes. No new key-on is sent during the eight-second hold.
  for(unsigned cue:{1u,2u,3u,7u,12u,34u}) for(unsigned ch=0;ch<4;++ch) {
   fm.configure(mode,48000);fm.cue(cue);notes={};
   notes[ch]={true,15,60,static_cast<std::uint16_t>(ch==3 ? 8 : ch==2 ? 126 : 253),0xa827};
   fm.voices(notes,1789773);double early=0,late=0;unsigned clipped=0;
   for(unsigned i=0;i<48000*8;++i) {
    const int value=fm.sample();const double power=double(value)*value;
    if(i>=48000 && i<96000) early+=power;
    if(i>=48000*7) late+=power;
    if(value<=-32767 || value>=32767) ++clipped;
   }
   early=std::sqrt(early/48000);late=std::sqrt(late/48000);
   std::cout<<"cue "<<cue<<" voice "<<ch<<" held RMS "<<early<<" -> "<<late<<'\n';
   check(late>200,"held FM voice too quiet");
   check(late>early*.65,"held FM voice faded despite constant NES volume");
   check(clipped==0,"individual FM voice clipped");
   notes[ch].volume=8;notes[ch].remaining=59;fm.voices(notes,1789773);
   double medium=0;for(unsigned i=0;i<48000;++i){const double v=fm.sample();if(i>=24000)medium+=v*v;}
   const double ratio=std::sqrt(medium/24000)/late;
   check(ratio>.4 && ratio<.7,"FM mid-volume does not follow linear NES amplitude");
   notes[ch].volume=3;notes[ch].remaining=58;fm.voices(notes,1789773);
   double quiet=0;for(unsigned i=0;i<48000;++i){const double v=fm.sample();if(i>=24000)quiet+=v*v;}
   check(std::sqrt(quiet/24000)<late*.35,"FM voice ignores NES volume envelope");
  }
  for(unsigned cue:{1u,2u,3u,7u,12u,34u}) {
   fm.configure(mode,48000);fm.cue(cue);
   for(unsigned ch=0;ch<4;++ch) notes[ch]={true,15,60,static_cast<std::uint16_t>(ch==3 ? 8 : ch==2 ? 126 : ch==1 ? 190 : 253),0xa827};
   fm.voices(notes,1789773);unsigned clipped=0;int mix_peak=0;
   for(unsigned i=0;i<48000;++i){const int v=fm.sample();mix_peak=std::max(mix_peak,std::abs(v));if(v<=-32767 || v>=32767)++clipped;}
   std::cout<<"cue "<<cue<<" full mix peak "<<mix_peak<<'\n';
   check(!clipped,"four-voice FM arrangement clipped");
  }
 }
 FmMusicRenderer dry;dry.configure(AudioRendering::Nes,48000);check(dry.sample()==0,"NES mode generates replacement audio");
 std::cout<<"FM chip output, note pitch, exact resume and corrupt-state rejection passed\n";
}
