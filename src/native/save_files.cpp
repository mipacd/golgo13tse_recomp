#include "save_files.hpp"
#include "checkpoint_codec.hpp"
#include <fstream>

namespace golgo13::native {
std::filesystem::path NativeFileSaves::path(unsigned slot) const {
    return directory_/("native-slot-"+std::string(slot<10 ? "0" : "")+std::to_string(slot)+".g13s");
}
bool NativeFileSaves::exists(unsigned slot) const {
    if(slot>50)return false;
    std::error_code error;auto file=path(slot);const bool primary=std::filesystem::is_regular_file(file,error);
    file+=".bak";return primary || std::filesystem::is_regular_file(file,error);
}
bool NativeFileSaves::save(unsigned slot,std::string& error) {
    error.clear();if(slot>50){error="INVALID SAVE SLOT";return false;}
    std::vector<std::uint8_t> bytes;if(!game_.export_save(bytes,error))return false;
    std::error_code failure;std::filesystem::create_directories(directory_,failure);
    if(failure){error="CANNOT CREATE SAVE DIRECTORY";return false;}
    const auto file=path(slot);auto temporary=file;temporary+=".tmp";auto backup=file;backup+=".bak";
    {std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());output.flush();
        if(!output){error="CANNOT WRITE NATIVE SAVE";return false;}
        output.close();if(!output){error="CANNOT CLOSE NATIVE SAVE";return false;}}
    const bool existed=std::filesystem::exists(file,failure);
    if(failure){error="CANNOT CHECK SAVE FILE";return false;}
    if(existed) {
        std::filesystem::remove(backup,failure);
        if(!failure)std::filesystem::rename(file,backup,failure);
        if(failure){error="CANNOT BACK UP SAVE FILE";return false;}
    }
    std::filesystem::rename(temporary,file,failure);
    if(failure) {
        if(existed){std::error_code rollback;std::filesystem::rename(backup,file,rollback);}
        error="CANNOT REPLACE SAVE FILE";return false;
    }
    return true;
}
bool NativeFileSaves::load(unsigned slot,std::string& error) {
    error.clear();if(slot>50){error="INVALID SAVE SLOT";return false;}
    bool found=false;
    for(unsigned attempt=0;attempt<2;++attempt) {
        auto file=path(slot);if(attempt)file+=".bak";
        std::ifstream input(file,std::ios::binary|std::ios::ate);if(!input)continue;
        found=true;const auto size=input.tellg();
        if(size<=0 || size>maximum_native_save_bytes){error="INVALID SAVE FILE SIZE";continue;}
        input.seekg(0);std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        input.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
        if(!input){error="CANNOT READ NATIVE SAVE";continue;}
        if(game_.import_save(bytes,error)){error.clear();return true;}
    }
    if(!found)error="SAVE FILE NOT FOUND";
    return false;
}
} // namespace golgo13::native
