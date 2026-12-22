#pragma once
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>
namespace golgo13::native {
// Streaming, explicitly little-endian PCM. It does not retain a whole run in
// memory, including indefinite interactive sessions stopped by the user.
class WaveFile {
public:
    WaveFile(const std::string& path,unsigned sample_rate);
    ~WaveFile();
    void write(const std::int16_t* samples,std::size_t count);
    void finish();
private:
    std::ofstream file_;
    std::vector<char> bytes_;
    std::uint32_t data_bytes_=0;
    bool finished_=false;
    void word(std::uint16_t value);
    void dword(std::uint32_t value);
};
}
