#include "input_menu.hpp"
#include "ui_font.hpp"
#include <algorithm>
#include <cctype>

namespace golgo13::native {
// Authored 5x7 uppercase font. No reference overlay/font assets are required.
const std::uint8_t* ui_glyph(char c) {
    static constexpr std::uint8_t letters[26][7]={
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
        {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4},{17,17,17,21,21,27,17},{17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}};
    static constexpr std::uint8_t numbers[10][7]={
        {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14}};
    static constexpr std::uint8_t punctuation[][7]={
        {0,0,0,0,0,0,0},{0,0,0,31,0,0,0},{1,2,2,4,8,8,16},{0,4,4,0,4,4,0},
        {0,0,0,0,0,4,4},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},
        {0,4,4,31,4,4,0},{0,0,0,0,0,0,31},{14,17,1,2,4,0,4}};
    c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if(c>='A' && c<='Z')return letters[c-'A'];
    if(c>='0' && c<='9')return numbers[c-'0'];
    const std::string symbols=" -/:.()+_?";
    const auto i=symbols.find(c);return punctuation[i==std::string::npos ? 9 : i];
}
namespace {
void text(std::array<std::uint32_t,256*240>& pixels,unsigned x,unsigned y,const std::string& value,std::uint32_t color) {
    for(char c:value) {
        if(x+5>252 || y+7>240)break;
        const auto* rows=ui_glyph(c);
        for(unsigned row=0;row<7;++row)for(unsigned col=0;col<5;++col)
            if(rows[row]&(16>>col))pixels[(y+row)*256+x+col]=color;
        x+=6;
    }
}
}
void draw_native_menu(std::array<std::uint32_t,256*240>& pixels,const golgo::host::RemasterMenu& menu,bool keyboard) {
    pixels.fill(0xFF101A27);text(pixels,8,8,menu.title(),0xFF88E6DD);
    const auto rows=menu.rows();
    const unsigned first=menu.selected()>=8 ? menu.selected()-7 : 0;
    for(unsigned i=first;i<rows.size() && i<first+8;++i) {
        const unsigned y=28+(i-first)*21;
        if(i==menu.selected())for(unsigned line=y;line<y+19;++line)
            std::fill(pixels.begin()+line*256+4,pixels.begin()+line*256+252,0xFF29485E);
        const auto color=!rows[i].enabled ? 0xFF77818Cu : i==menu.selected() ? 0xFFFFDE79u : 0xFFF3F6F9u;
        text(pixels,8,y+1,rows[i].label,color);text(pixels,8,y+10,rows[i].value,color);
    }
    text(pixels,8,206,keyboard ? "ENTER/A SELECT  ESC/B BACK" : "DPAD / A SELECT  B BACK",0xFF88E6DD);
    if(menu.capturing_mapping())text(pixels,8,218,keyboard ? "ESC CANCEL / DELETE CLEAR" : "START+Y CANCEL / B+Y CLEAR",0xFFFFDE79);
    else text(pixels,8,218,menu.message(),0xFFFFDE79);
}
} // namespace golgo13::native
