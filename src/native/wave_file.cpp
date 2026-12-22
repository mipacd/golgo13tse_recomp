#include "wave_file.hpp"
#include <limits>
#include <stdexcept>
namespace golgo13::native {
void WaveFile::word(std::uint16_t value) {
    const char bytes[]{static_cast<char>(value),static_cast<char>(value>>8)};
    file_.write(bytes,2);
}
void WaveFile::dword(std::uint32_t value) {word(value&65535);word(value>>16);}
WaveFile::WaveFile(const std::string& path,unsigned rate):file_(path,std::ios::binary) {
    if(!file_)throw std::runtime_error("Cannot open native WAV capture");
    file_.write("RIFF",4);dword(36);file_.write("WAVEfmt ",8);dword(16);word(1);word(1);
    dword(rate);dword(rate*2);word(2);word(16);file_.write("data",4);dword(0);
    if(!file_)throw std::runtime_error("Cannot write native WAV header");
}
WaveFile::~WaveFile() {try {finish();}catch(...) {/* Destructors cannot report a second I/O failure. */}}
void WaveFile::write(const std::int16_t* samples,std::size_t count) {
    if(finished_ || (!samples && count))throw std::logic_error("Invalid WAV write");
    if(count>(std::numeric_limits<std::uint32_t>::max()-36u-data_bytes_)/2u)
        throw std::runtime_error("Native WAV capture exceeds RIFF size limit");
    bytes_.resize(count*2);
    for(std::size_t i=0;i<count;++i) {
        const auto sample=static_cast<std::uint16_t>(samples[i]);
        bytes_[i*2]=static_cast<char>(sample);bytes_[i*2+1]=static_cast<char>(sample>>8);
    }
    file_.write(bytes_.data(),static_cast<std::streamsize>(bytes_.size()));
    if(!file_)throw std::runtime_error("Cannot write native WAV samples");
    data_bytes_+=static_cast<std::uint32_t>(bytes_.size());
}
void WaveFile::finish() {
    if(finished_)return;
    file_.seekp(4);dword(36+data_bytes_);file_.seekp(40);dword(data_bytes_);file_.flush();
    if(!file_)throw std::runtime_error("Cannot finalize native WAV capture");
    finished_=true;
}
}
