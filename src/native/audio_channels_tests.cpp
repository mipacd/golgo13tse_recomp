#include "audio_expander.hpp"
#include "input_menu.hpp"
#include "pcm_queue.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void mixer_checks() {
    std::vector<std::int16_t> source(12000);
    for(unsigned i=0;i<source.size();++i)source[i]=static_cast<std::int16_t>(28000*std::sin(i*0.31));
    const auto original=source;
    AudioExpander mono;mono.configure(44100,1);std::size_t samples=0;
    require(mono.process(source.data(),source.size(),samples)==source.data() && samples==source.size(),"Mono must be zero-copy exact PCM");
    for(int channels:{2,6,8}) {
        AudioExpander whole,split;whole.configure(44100,channels);split.configure(44100,channels);
        const auto* data=whole.process(source.data(),source.size(),samples);
        std::vector<std::int16_t> expected(data,data+samples),actual;
        for(unsigned offset=0;offset<source.size();) {
            const auto size=std::min<unsigned>(1+offset%733,source.size()-offset);
            data=split.process(source.data()+offset,size,samples);actual.insert(actual.end(),data,data+samples);offset+=size;
        }
        require(expected==actual && source==original,"Expansion depends on block boundaries or mutates PSG PCM");
        for(int speaker=0;speaker<channels;++speaker) {
            bool audible=false;for(unsigned i=speaker;i<expected.size();i+=channels)audible|=expected[i]!=0;
            require(audible,"Selected speaker is silent");
        }
        bool width=false;for(unsigned i=0;i<expected.size();i+=channels)width|=expected[i]!=expected[i+1];
        require(width,"Stereo sides must differ");
        whole.reset();std::vector<std::int16_t> silence(2000);data=whole.process(silence.data(),silence.size(),samples);
        require(std::all_of(data,data+samples,[](auto value){return value==0;}),"Pause/load leaks delayed ambience");
    }
    const auto bass_energy=[](float frequency) {
        AudioExpander mixer;mixer.configure(44100,6);std::vector<std::int16_t> tone(12000);
        for(unsigned i=0;i<tone.size();++i)tone[i]=static_cast<std::int16_t>(20000*std::sin(6.2831853f*frequency*i/44100));
        std::size_t count=0;const auto* data=mixer.process(tone.data(),tone.size(),count);double energy=0;
        for(unsigned i=4410;i<tone.size();++i)energy+=double(data[i*6+3])*data[i*6+3];return energy;
    };
    require(bass_energy(60)>100*bass_energy(6000),"LFE does not suppress high frequencies");
}
void queue_checks() {
    PcmFrameQueue queue;
    for(unsigned channels:{1,2}) {
        require(queue.configure(channels),"Queue rejected hardware channel count");
        constexpr unsigned extra=17,frames=PcmFrameQueue::capacity+extra;
        std::vector<std::int16_t> input(frames*channels),output((PcmFrameQueue::capacity+3)*channels);
        for(unsigned i=0;i<frames;++i)for(unsigned ch=0;ch<channels;++ch)input[i*channels+ch]=static_cast<std::int16_t>((i*19+ch*1701)%32000);
        require(queue.append(input.data(),frames)==extra,"Queue overflow is not measured in frames");
        require(queue.read(output.data(),PcmFrameQueue::capacity+3)==3,"Queue underflow is not measured in frames");
        require(std::equal(input.begin()+extra*channels,input.end(),output.begin()),"Ring wrap/overflow changed channel alignment");
        require(std::all_of(output.end()-3*channels,output.end(),[](auto v){return v==0;}),"Underflow must fill all speakers with silence");

        // Leave unread frames near the end of the ring, then cross the wrap
        // with an append that also evicts part of the existing audio.
        queue.clear();
        constexpr unsigned near_end=PcmFrameQueue::capacity-11;
        require(queue.append(input.data(),near_end)==0,"Unexpected initial overflow");
        require(queue.read(output.data(),near_end-7)==0 && queue.frames()==7,"Partial read lost queued audio");
        const auto* next=input.data()+14*channels;
        constexpr unsigned next_frames=PcmFrameQueue::capacity-2;
        require(queue.append(next,next_frames)==5 && queue.frames()==PcmFrameQueue::capacity,"Overflow did not evict exactly five queued frames");
        require(queue.read(output.data(),PcmFrameQueue::capacity)==0,"Unexpected underflow after wrapped append");
        require(std::equal(input.data()+(near_end-2)*channels,input.data()+near_end*channels,output.data()),"Overflow changed the retained queued frames");
        require(std::equal(next,next+next_frames*channels,output.data()+2*channels),"Wrapped batch changed PCM order");
        require(queue.append(nullptr,0)==0 && queue.read(nullptr,0)==0,"Empty transfer must be a no-op");

        queue.append(input.data(),25);queue.clear();require(!queue.frames(),"Pause retained device PCM");
        require(!queue.configure(6) && queue.channels()==channels,"Unsupported queue channels mutated output");
    }
}
struct Host final : NativeMenuHost {
    AudioChannels channels=AudioChannels::Mono;NativeSettings saved;bool reject=false;
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "CONTROL";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& settings,std::string&) override{saved=settings;return true;}
    void request_quit() override{}
    bool audio_channels_available() const override{return true;}
    unsigned audio_channel_modes() const override{return 2;}
    bool set_audio_channels(AudioChannels mode,std::string& error) override {
        if(reject){error="DEVICE REJECTED";return false;}
        channels=mode;return true;
    }
};
void menu_checks() {
    Host host;InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
    NativeSettings settings;settings.input=profile;settings.audio_channels=AudioChannels::Surround71;
    require(menu.restore_preferences(settings) && host.channels==AudioChannels::Mono,"Unsupported saved layout not normalized");
    PhysicalInput physical;menu.sample(physical,0);
    physical.keys[18]=true;menu.sample(physical,0);physical.keys[18]=false;menu.sample(physical,0);
    const auto press=[&](unsigned nav){menu.sample(physical,nav);menu.sample(physical,0);};
    for(unsigned i=0;i<5;++i)press(NavDown);press(NavAccept);
    require(menu.view().title()=="AUDIO","Audio page unavailable");
    press(NavRight);require(host.channels==AudioChannels::Stereo && host.saved.audio_channels==AudioChannels::Stereo,"Stereo not applied/persisted");
    press(NavRight);require(host.channels==AudioChannels::Mono && menu.view().audio_channels()==AudioChannels::Mono,"Two-channel hardware cycled to surround");
    host.reject=true;press(NavLeft);
    require(menu.view().audio_channels()==AudioChannels::Mono && host.saved.audio_channels==AudioChannels::Mono && menu.view().message().find("DEVICE REJECTED")!=std::string::npos,"Rejected layout changed preferences or hid error");
}
}
int main(){try{mixer_checks();queue_checks();menu_checks();std::cout<<"Native channel routing, ambience, complete-frame staging and menu rollback passed\n";}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
