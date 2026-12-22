#include "../src/host/maze_turn_audio.hpp"
#include <cstdlib>
#include <iostream>
using namespace golgo::host;
void check(bool ok,const char* why) {if (!ok) {std::cerr<<why<<'\n';std::exit(1);}}
int main() {
 MazeTurnAudio fix;
 const std::array<std::uint8_t,4> note{0x75,8,0xef,0x0b};
 check(fix.control(0,note,true,true,true)==0x75,"first note suppressed");
 check(fix.control(0,note,true,true,true)==0x55,"redundant restoration retained");
 check(fix.control(0,note,true,true,false)==0x75,"Off changed the driver");
 check(fix.control(0,note,true,false,true)==0x75,"normal articulation suppressed");
 auto changed=note;changed[2]++;
 check(fix.control(0,changed,true,true,true)==0x75,"new pitch suppressed");
 changed[1]++;
 check(fix.control(0,changed,true,true,true)==0x75,"sweep change suppressed");
 changed[0]^=0x40;
 check(fix.control(0,changed,true,true,true)==changed[0],"duty change suppressed");
 fix.control(0,changed,false,true,true);
 check(fix.control(0,changed,true,true,true)==changed[0],"newly enabled note suppressed");
 check(fix.control(1,note,true,true,true)==0x75,"channels share history");
 fix.reset();check(fix.control(0,note,true,true,true)==0x75,"reset retained stale history");
 fix.reset();fix.control(0,note,true,true,true,0xae64,7);
 check(fix.control(0,note,true,true,true,0xae64,6)==0x55,"held note not corrected");
 check(fix.control(0,note,true,true,true,0xae66,5)==0x75,"same-pitch new note suppressed");
 check(fix.control(0,note,true,true,true,0xae66,4)==0x55,"new held note not corrected");
 check(fix.control(0,note,true,true,true,0xae66,8)==0x75,"same-stream repeated note suppressed");
 std::cout<<"maze pulse restart policy tests passed\n";
}
