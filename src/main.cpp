#include "nes.hpp"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#if defined(GOLGO_SWITCH)
#include <switch.h>
#endif

static std::vector<uint8_t> load(const std::string& path) {
 std::ifstream file(path,std::ios::binary);
 if(!file) throw std::runtime_error("cannot open " + path);
 return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
static uint8_t keyboard() {
 const uint8_t* key=SDL_GetKeyboardState(nullptr);
 return (key[SDL_SCANCODE_Z]?1:0)|(key[SDL_SCANCODE_X]?2:0)|
  (key[SDL_SCANCODE_RSHIFT]?4:0)|(key[SDL_SCANCODE_RETURN]?8:0)|
  (key[SDL_SCANCODE_UP]?16:0)|(key[SDL_SCANCODE_DOWN]?32:0)|
  (key[SDL_SCANCODE_LEFT]?64:0)|(key[SDL_SCANCODE_RIGHT]?128:0);
}
static uint8_t gamepad(SDL_GameController* pad) {
 if(!pad)return 0;
 auto b=[&](SDL_GameControllerButton button){return SDL_GameControllerGetButton(pad,button)!=0;};
 return (b(SDL_CONTROLLER_BUTTON_A)?1:0)|(b(SDL_CONTROLLER_BUTTON_B)?2:0)|
  (b(SDL_CONTROLLER_BUTTON_BACK)?4:0)|(b(SDL_CONTROLLER_BUTTON_START)?8:0)|
  (b(SDL_CONTROLLER_BUTTON_DPAD_UP)?16:0)|(b(SDL_CONTROLLER_BUTTON_DPAD_DOWN)?32:0)|
  (b(SDL_CONTROLLER_BUTTON_DPAD_LEFT)?64:0)|(b(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)?128:0);
}
static void wav(const std::string& path,const std::vector<int16_t>& samples) {
 std::ofstream file(path,std::ios::binary);
 if(!file)throw std::runtime_error("cannot write " + path);
 auto u16=[&](uint16_t v){file.put(static_cast<char>(v));file.put(static_cast<char>(v>>8));};
 auto u32=[&](uint32_t v){u16(v&0xffff);u16(v>>16);};
 uint32_t bytes=static_cast<uint32_t>(samples.size()*2);
 file.write("RIFF",4);u32(36+bytes);file.write("WAVEfmt ",8);u32(16);
 u16(1);u16(1);u32(44100);u32(88200);u16(2);u16(16);
 file.write("data",4);u32(bytes);
 for(int16_t sample:samples)u16(static_cast<uint16_t>(sample));
}
int main(int argc,char** argv) {
 try {
#if defined(GOLGO_SWITCH)
  romfsInit();
  std::string asset_dir="romfs:/assets";
#elif defined(GOLGO_VITA)
  std::string asset_dir="app0:/assets";
#elif defined(GOLGO_DREAMCAST)
  std::string asset_dir="/cd/assets";
#else
  std::string asset_dir="assets";
#endif
  std::string screenshot;
  std::string audio_capture;
  int headless=0;
  int start_frame=-1;
  int start_duration=3;
  for(int i=1;i<argc;i++) {
   std::string arg=argv[i];
   if(arg=="--headless"&&i+1<argc)headless=std::stoi(argv[++i]);
   else if(arg=="--assets"&&i+1<argc)asset_dir=argv[++i];
   else if(arg=="--screenshot"&&i+1<argc)screenshot=argv[++i];
   else if(arg=="--audio-wav"&&i+1<argc)audio_capture=argv[++i];
   else if(arg=="--start-frame"&&i+1<argc)start_frame=std::stoi(argv[++i]);
   else if(arg=="--start-duration"&&i+1<argc)start_duration=std::stoi(argv[++i]);
   else throw std::runtime_error("usage: golgo13 [--assets DIRECTORY] [--headless FRAMES] [--start-frame FRAME] [--start-duration FRAMES] [--screenshot FILE.ppm] [--audio-wav FILE.wav]");
  }
  Nes nes(load(asset_dir+"/prg.bin"),load(asset_dir+"/chr.bin"));
  if(headless>0) {
   std::vector<int16_t> captured;
   if(!audio_capture.empty())captured.reserve(static_cast<size_t>(headless)*735);
   for(int i=0;i<headless;i++) {
    nes.set_buttons(start_frame>=0 && i>=start_frame && i<start_frame+start_duration?8:0);
    nes.frame();
    if(!audio_capture.empty()) {auto samples=nes.audio_frame();captured.insert(captured.end(),samples.begin(),samples.end());}
   }
   if(!audio_capture.empty())wav(audio_capture,captured);
   uint32_t hash=2166136261u;
   for(uint32_t pixel:nes.pixels())hash=(hash^pixel)*16777619u;
   if(!screenshot.empty()) {
    std::ofstream image(screenshot,std::ios::binary);image<<"P6\n256 240\n255\n";
    for(uint32_t pixel:nes.pixels()) {char rgb[]={static_cast<char>(pixel>>16),static_cast<char>(pixel>>8),static_cast<char>(pixel)};image.write(rgb,3);}
   }
   std::printf("frames=%d instructions=%llu pc=%04x bank=%02x ppu=%02x framebuffer=%08x\n",headless,
    static_cast<unsigned long long>(nes.instructions()),nes.program_counter(),nes.program_bank(),nes.ppu_status(),hash);
   return 0;
  }
  SDL_SetMainReady();
  if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_GAMECONTROLLER)!=0)throw std::runtime_error(SDL_GetError());
  SDL_Window* window=SDL_CreateWindow("Golgo 13: Top Secret Episode",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,768,720,SDL_WINDOW_SHOWN);
  if(!window)throw std::runtime_error(SDL_GetError());
  SDL_Renderer* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED);
  if(!renderer)renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
  if(!renderer)throw std::runtime_error(SDL_GetError());
  SDL_RenderSetLogicalSize(renderer,256,240);
  SDL_Texture* texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,256,240);
  if(!texture)throw std::runtime_error(SDL_GetError());
  SDL_AudioSpec want{};want.freq=44100;want.format=AUDIO_S16SYS;want.channels=1;want.samples=1024;
  SDL_AudioDeviceID audio=SDL_OpenAudioDevice(nullptr,0,&want,nullptr,0);
  if(audio)SDL_PauseAudioDevice(audio,0);
  SDL_GameController* pad=nullptr;
  for(int i=0;i<SDL_NumJoysticks();i++)if(SDL_IsGameController(i)){pad=SDL_GameControllerOpen(i);break;}
  bool running=true;
  Uint32 next=SDL_GetTicks();
  unsigned frame_fraction=0;
  while(running) {
   SDL_Event event;
   while(SDL_PollEvent(&event)) {
    if(event.type==SDL_QUIT)running=false;
    if(event.type==SDL_KEYDOWN&&event.key.keysym.sym==SDLK_ESCAPE)running=false;
   }
   nes.set_buttons(keyboard()|gamepad(pad));
   nes.frame();
   SDL_UpdateTexture(texture,nullptr,nes.pixels().data(),256*sizeof(uint32_t));
   SDL_RenderClear(renderer);SDL_RenderCopy(renderer,texture,nullptr,nullptr);SDL_RenderPresent(renderer);
   auto samples=nes.audio_frame();
   if(audio && SDL_GetQueuedAudioSize(audio)<44100*2/5)
    SDL_QueueAudio(audio,samples.data(),static_cast<Uint32>(samples.size()*sizeof(int16_t)));
   frame_fraction+=1000;
   next+=frame_fraction/60;
   frame_fraction%=60;
   Uint32 now=SDL_GetTicks();
   if(static_cast<Sint32>(next-now)>0)SDL_Delay(next-now);
   else next=now;
  }
  if(pad)SDL_GameControllerClose(pad);
  if(audio)SDL_CloseAudioDevice(audio);
  SDL_DestroyTexture(texture);SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
#if defined(GOLGO_SWITCH)
  romfsExit();
#endif
  return 0;
 } catch(const std::exception& error) {std::fprintf(stderr,"error: %s\n",error.what());return 1;}
}
