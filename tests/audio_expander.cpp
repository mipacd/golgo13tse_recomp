#include "../src/host/audio_expander.hpp"
#include <cstdlib>
#include <iostream>
#include <numeric>
using namespace golgo::host;
void require(bool ok,const char* message) { if (!ok) { std::cerr<<message<<'\n'; std::exit(1); } }
int main() {
    std::vector<std::int16_t> source(9600);
    for (std::size_t i=0;i<source.size();++i) source[i]=static_cast<std::int16_t>(28000*std::sin(i*0.31));
    AudioExpander original; original.configure(48000,1); std::size_t count=0;
    require(original.process(source.data(),source.size(),count)==source.data() && count==source.size(),"Mono must be bit exact");
    for (int channels : {2,6,8}) {
        AudioExpander whole,split; whole.configure(48000,channels); split.configure(48000,channels);
        const auto* pixels=whole.process(source.data(),source.size(),count);
        require(count==source.size()*channels,"interleaved sample count must match the output layout");
        std::vector<std::int16_t> expected(pixels,pixels+count),actual;
        for (std::size_t offset=0;offset<source.size();offset+=137) {
            const auto size=std::min<std::size_t>(137,source.size()-offset);
            const auto* data=split.process(source.data()+offset,size,count); actual.insert(actual.end(),data,data+count);
        }
        require(expected==actual,"audio output must not depend on host block boundaries");
        for (int channel=0;channel<channels;++channel) {
            bool sound=false; for (std::size_t i=channel;i<expected.size();i+=channels) sound|=expected[i]!=0;
            require(sound,"each selected speaker must receive audio");
        }
        bool width=false; for (std::size_t i=0;i<expected.size();i+=channels) width|=expected[i]!=expected[i+1];
        require(width,"stereo expansion must provide distinct left/right content");
        if (channels>=6) require(expected[channels*100+2]!=expected[channels*100+3],"LFE must not be a copy of center");
        whole.reset(); std::fill(source.begin(),source.end(),0);
        const auto* silent=whole.process(source.data(),source.size(),count);
        require(std::all_of(silent,silent+count,[](auto sample){return sample==0;}),"pause/load reset must discard delayed audio");
        for (std::size_t i=0;i<source.size();++i) source[i]=static_cast<std::int16_t>(28000*std::sin(i*0.31));
    }
    auto lfe_energy=[](double hz) {
        AudioExpander mixer; mixer.configure(48000,6); std::vector<std::int16_t> tone(12000);
        for (std::size_t i=0;i<tone.size();++i) tone[i]=static_cast<std::int16_t>(20000*std::sin(6.283185307179586*hz*i/48000));
        std::size_t count=0; const auto* output=mixer.process(tone.data(),tone.size(),count); double energy=0;
        for (std::size_t i=4800;i<tone.size();++i) energy+=double(output[i*6+3])*output[i*6+3];
        return energy;
    };
    require(lfe_energy(60)>lfe_energy(6000)*100,"LFE must suppress high-frequency content");
    std::cout<<"Mono identity, 2/6/8-channel routing, stereo width, bass filtering, block continuity and reset passed\n";
}
