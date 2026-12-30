#include "vita_platform.hpp"
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <cstdarg>
#include <algorithm>
#include <psp2/io/fcntl.h>

// VitaSDK startup symbols. Keep platform memory/stack policy out of the engine.
extern "C" {
unsigned int _newlib_heap_size_user=128u*1024u*1024u;
unsigned int _sceUserMainThreadStackSize=2u*1024u*1024u;
}
namespace golgo13::native::vita {
void log(const char* format,...){
    // Use a Vita file descriptor directly. Redirected newlib stdout/stderr can
    // remain console streams on the handheld, leaving freopen's file empty.
    char text[2048];va_list args;va_start(args,format);
    const int count=std::vsnprintf(text,sizeof(text),format,args);va_end(args);
    if(count<=0)return;
    const auto file=sceIoOpen("ux0:data/Golgo13Recomp/log.txt",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
    if(file<0)return;
    unsigned written=0,total=std::min<unsigned>(unsigned(count),sizeof(text)-1);
    while(written<total){const int result=sceIoWrite(file,text+written,total-written);if(result<=0)break;written+=unsigned(result);}
    sceIoClose(file);
}
void initialize(){
    std::error_code error;
    std::filesystem::create_directories(data_directory,error);
    if(error)throw std::runtime_error("Cannot create ux0:data/Golgo13Recomp");
}
}
