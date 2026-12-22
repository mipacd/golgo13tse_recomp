#include "nes.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

namespace {
constexpr uint8_t C=1,Z=2,I=4,D=8,B=16,V=64,N=128;
constexpr uint32_t rgb[64] = {
 0x666666,0x002a88,0x1412a7,0x3b00a4,0x5c007e,0x6e0040,0x6c0700,0x561d00,
 0x333500,0x0b4800,0x005200,0x004f08,0x00404d,0x000000,0x000000,0x000000,
 0xadadad,0x155fd9,0x4240ff,0x7527fe,0xa01acc,0xb71e7b,0xb53120,0x994e00,
 0x6b6d00,0x388700,0x0c9300,0x008f32,0x007c8d,0x000000,0x000000,0x000000,
 0xfffeff,0x64b0ff,0x9290ff,0xc676ff,0xf36aff,0xfe6ecc,0xfe8170,0xea9e22,
 0xbcbe00,0x88d800,0x5ce430,0x45e082,0x48cdde,0x4f4f4f,0x000000,0x000000,
 0xfffeff,0xc0dfff,0xd3d2ff,0xe8c8ff,0xfbc2ff,0xfec4ea,0xfeccc5,0xf7d8a5,
 0xe4e594,0xcfef96,0xbdf4ab,0xb3f3cc,0xb5ebf2,0xb8b8b8,0x000000,0x000000
};
enum Mode { IMP, ACC, IMM, ZP, ZPX, ZPY, ABS, ABX, ABY, IDX, IDY, IND, REL };
enum Op { BAD, ORA, AND, EOR, ADC, STA, LDA, CMP, SBC, ASL, ROL, LSR, ROR,
 STX, LDX, DEC, INC, BIT, JMP, JSR, RTS, RTI, BRK, BPL, BMI, BVC, BVS,
 BCC, BCS, BNE, BEQ, CPY, CPX, LDY, STY, TAX, TXA, TAY, TYA, TSX, TXS,
 PHA, PLA, PHP, PLP, CLC, SEC, CLI, SEI, CLV, CLD, SED, INX, INY, DEX, DEY, NOP };
struct Instruction { Op op = BAD; Mode mode = IMP; uint8_t cycles = 2; };
const std::array<Instruction,256>& opcode_table() {
 static const auto table = [] {
  std::array<Instruction,256> t{};
  auto set=[&](Op op, Mode mode, int cycles, std::initializer_list<int> codes) {
   for(int code:codes) t[code]={op,mode,static_cast<uint8_t>(cycles)};
  };
  const Op family[]={ORA,AND,EOR,ADC,STA,LDA,CMP,SBC};
  for(int i=0;i<8;i++) {
   int b=i*0x20;
   set(family[i],IDX,6,{b+0x01}); set(family[i],ZP,3,{b+0x05});
   set(family[i],ABS,4,{b+0x0d}); set(family[i],IDY,5,{b+0x11});
   set(family[i],ZPX,4,{b+0x15}); set(family[i],ABY,4,{b+0x19});
   set(family[i],ABX,4,{b+0x1d});
   if(i!=4) set(family[i],IMM,2,{b+0x09});
  }
  set(STA,IDY,6,{0x91}); set(STA,ABY,5,{0x99}); set(STA,ABX,5,{0x9d});
  set(ASL,ACC,2,{0x0a}); set(ASL,ZP,5,{0x06}); set(ASL,ZPX,6,{0x16}); set(ASL,ABS,6,{0x0e}); set(ASL,ABX,7,{0x1e});
  set(ROL,ACC,2,{0x2a}); set(ROL,ZP,5,{0x26}); set(ROL,ZPX,6,{0x36}); set(ROL,ABS,6,{0x2e}); set(ROL,ABX,7,{0x3e});
  set(LSR,ACC,2,{0x4a}); set(LSR,ZP,5,{0x46}); set(LSR,ZPX,6,{0x56}); set(LSR,ABS,6,{0x4e}); set(LSR,ABX,7,{0x5e});
  set(ROR,ACC,2,{0x6a}); set(ROR,ZP,5,{0x66}); set(ROR,ZPX,6,{0x76}); set(ROR,ABS,6,{0x6e}); set(ROR,ABX,7,{0x7e});
  set(STX,ZP,3,{0x86}); set(STX,ZPY,4,{0x96}); set(STX,ABS,4,{0x8e});
  set(LDX,IMM,2,{0xa2}); set(LDX,ZP,3,{0xa6}); set(LDX,ZPY,4,{0xb6}); set(LDX,ABS,4,{0xae}); set(LDX,ABY,4,{0xbe});
  set(DEC,ZP,5,{0xc6}); set(DEC,ZPX,6,{0xd6}); set(DEC,ABS,6,{0xce}); set(DEC,ABX,7,{0xde});
  set(INC,ZP,5,{0xe6}); set(INC,ZPX,6,{0xf6}); set(INC,ABS,6,{0xee}); set(INC,ABX,7,{0xfe});
  set(BIT,ZP,3,{0x24}); set(BIT,ABS,4,{0x2c});
  set(JMP,ABS,3,{0x4c}); set(JMP,IND,5,{0x6c}); set(JSR,ABS,6,{0x20});
  set(RTS,IMP,6,{0x60}); set(RTI,IMP,6,{0x40}); set(BRK,IMP,7,{0x00});
  set(BPL,REL,2,{0x10}); set(BMI,REL,2,{0x30}); set(BVC,REL,2,{0x50}); set(BVS,REL,2,{0x70});
  set(BCC,REL,2,{0x90}); set(BCS,REL,2,{0xb0}); set(BNE,REL,2,{0xd0}); set(BEQ,REL,2,{0xf0});
  set(CPY,IMM,2,{0xc0}); set(CPY,ZP,3,{0xc4}); set(CPY,ABS,4,{0xcc});
  set(CPX,IMM,2,{0xe0}); set(CPX,ZP,3,{0xe4}); set(CPX,ABS,4,{0xec});
  set(LDY,IMM,2,{0xa0}); set(LDY,ZP,3,{0xa4}); set(LDY,ZPX,4,{0xb4}); set(LDY,ABS,4,{0xac}); set(LDY,ABX,4,{0xbc});
  set(STY,ZP,3,{0x84}); set(STY,ZPX,4,{0x94}); set(STY,ABS,4,{0x8c});
  set(TAX,IMP,2,{0xaa}); set(TXA,IMP,2,{0x8a}); set(TAY,IMP,2,{0xa8}); set(TYA,IMP,2,{0x98});
  set(TSX,IMP,2,{0xba}); set(TXS,IMP,2,{0x9a}); set(PHA,IMP,3,{0x48}); set(PLA,IMP,4,{0x68});
  set(PHP,IMP,3,{0x08}); set(PLP,IMP,4,{0x28}); set(CLC,IMP,2,{0x18}); set(SEC,IMP,2,{0x38});
  set(CLI,IMP,2,{0x58}); set(SEI,IMP,2,{0x78}); set(CLV,IMP,2,{0xb8}); set(CLD,IMP,2,{0xd8}); set(SED,IMP,2,{0xf8});
  set(INX,IMP,2,{0xe8}); set(INY,IMP,2,{0xc8}); set(DEX,IMP,2,{0xca}); set(DEY,IMP,2,{0x88});
  set(NOP,IMP,2,{0xea});
  return t;
 }();
 return table;
}
}

Nes::Nes(std::vector<uint8_t> program, std::vector<uint8_t> characters):prg_(std::move(program)),chr_(std::move(characters)) {
 if(prg_.size()!=131072 || chr_.size()!=131072) throw std::runtime_error("expected this game's 128 KiB PRG and CHR assets");
 reset();
}
void Nes::reset() {
 ram_.fill(0); save_ram_.fill(0); nametables_.fill(0); palette_.fill(0); oam_.fill(0); apu_.fill(0);
 a_=x_=y_=0; sp_=0xfd; p_=0x24; control_=mask_=status_=oam_addr_=0;
 v_=t_=0; fine_x_=read_buffer_=0; write_toggle_=nmi_pending_=false;
 shift_=0x10; mmc_control_=0x0c; chr0_=chr1_=prg_bank_=0;
 buttons_=latched_=0; strobe_=false; cpu_stall_=0; instructions_=0;
 std::fill(std::begin(audio_phase_),std::end(audio_phase_),0.0);noise_phase_=0;noise_shift_=1;
 pc_=static_cast<uint16_t>(program_read(0xfffc)|program_read(0xfffd)<<8);
}
uint8_t Nes::program_read(uint16_t address) const {
 int mode=(mmc_control_>>2)&3, bank=prg_bank_&15;
 int offset=0;
 if(mode<2) offset=((bank&14)*16384)+(address-0x8000);
 else if(mode==2) offset=(address<0xc000?0:bank*16384)+(address&0x3fff);
 else offset=(address<0xc000?bank*16384:7*16384)+(address&0x3fff);
 return prg_[offset%prg_.size()];
}
uint16_t Nes::mirror(uint16_t address) const {
 int table=((address-0x2000)>>10)&3;
 switch(mmc_control_&3) {
  case 0: table=0; break; case 1: table=1; break;
  case 2: table&=1; break; case 3: table>>=1; break;
 }
 return static_cast<uint16_t>(table*1024+(address&0x3ff));
}
uint8_t Nes::ppu_read(uint16_t address) const {
 address&=0x3fff;
 if(address<0x2000) {
  int bank=(mmc_control_&0x10)?(address<0x1000?chr0_:chr1_):(chr0_&~1);
  int offset=bank*4096+(address&((mmc_control_&0x10)?0xfff:0x1fff));
  return chr_[offset%chr_.size()];
 }
 if(address<0x3f00) return nametables_[mirror(address)];
 int index=address&31; if((index&3)==0) index&=15;
 return palette_[index];
}
void Nes::ppu_write(uint16_t address,uint8_t value) {
 address&=0x3fff;
 if(address>=0x2000 && address<0x3f00) nametables_[mirror(address)]=value;
 else if(address>=0x3f00) { int index=address&31; if((index&3)==0) index&=15; palette_[index]=value&63; }
}
uint8_t Nes::read(uint16_t address) {
 if(address<0x2000) return ram_[address&0x7ff];
 if(address<0x4000) {
  switch(address&7) {
   case 2: {uint8_t result=status_; status_&=~0x80; write_toggle_=false; return result;}
   case 4: return oam_[oam_addr_];
   case 7: {uint8_t value=ppu_read(v_), result=read_buffer_;
    if((v_&0x3fff)>=0x3f00) {result=value;read_buffer_=ppu_read(v_-0x1000);}
    else read_buffer_=value;
    v_+=control_&4?32:1; return result;}
  }
  return 0;
 }
 if(address==0x4016) {uint8_t value=latched_&1; if(!strobe_) latched_=(latched_>>1)|0x80; return value|0x40;}
 if(address==0x4017) return 0x40;
 if(address==0x4015) return 0;
 if(address<0x6000) return 0;
 if(address<0x8000) return save_ram_[address-0x6000];
 return program_read(address);
}
void Nes::write(uint16_t address,uint8_t value) {
 if(address<0x2000) {ram_[address&0x7ff]=value;return;}
 if(address<0x4000) {
  switch(address&7) {
   case 0: control_=value; t_=(t_&~0x0c00)|((value&3)<<10); if((value&0x80)&&(status_&0x80)) nmi_pending_=true; break;
   case 1: mask_=value; break;
   case 3: oam_addr_=value; break;
   case 4: oam_[oam_addr_++]=value; break;
   case 5: if(!write_toggle_) {fine_x_=value&7; t_=(t_&~0x001f)|(value>>3);} else t_=(t_&~0x73e0)|((value&7)<<12)|((value&0xf8)<<2); write_toggle_=!write_toggle_; break;
   case 6: if(!write_toggle_) t_=(t_&0x00ff)|((value&0x3f)<<8); else {t_=(t_&0x7f00)|value;v_=t_;} write_toggle_=!write_toggle_; break;
   case 7: ppu_write(v_,value);v_+=control_&4?32:1;break;
  }
  return;
 }
 if(address==0x4014) {for(int i=0;i<256;i++) oam_[oam_addr_++]=read(static_cast<uint16_t>(value*256+i));cpu_stall_+=513;return;}
 if(address==0x4016) {strobe_=value&1;if(strobe_) latched_=buttons_;else latched_=buttons_;return;}
 if(address>=0x4000 && address<=0x4017) {apu_[address-0x4000]=value;return;}
 if(address<0x6000) return;
 if(address<0x8000) {save_ram_[address-0x6000]=value;return;}
 if(value&0x80) {shift_=0x10;mmc_control_|=0x0c;return;}
 bool complete=shift_&1; shift_=(shift_>>1)|((value&1)<<4);
 if(complete) {switch((address>>13)&3) {case 0:mmc_control_=shift_;break;case 1:chr0_=shift_;break;case 2:chr1_=shift_;break;case 3:prg_bank_=shift_;break;}shift_=0x10;}
}
uint8_t Nes::fetch(){return read(pc_++);}
uint16_t Nes::word(){uint8_t lo=fetch();return static_cast<uint16_t>(lo|fetch()<<8);}
uint16_t Nes::indirect(uint16_t addr){return static_cast<uint16_t>(read(addr)|read((addr&0xff00)|((addr+1)&0xff))<<8);}
void Nes::push(uint8_t value){write(0x100|sp_--,value);}
uint8_t Nes::pop(){return read(0x100|++sp_);}
void Nes::flag(uint8_t bit,bool value){if(value)p_|=bit;else p_&=~bit;}
void Nes::zn(uint8_t value){flag(Z,value==0);flag(N,value&0x80);}
void Nes::adc(uint8_t value){int sum=a_+value+(p_&C);flag(C,sum>255);flag(V,(~(a_^value)&(a_^sum)&0x80)!=0);a_=static_cast<uint8_t>(sum);zn(a_);}
void Nes::compare(uint8_t left,uint8_t right){flag(C,left>=right);zn(static_cast<uint8_t>(left-right));}
void Nes::interrupt(uint16_t vector,bool brk){push(pc_>>8);push(pc_&255);push((p_|0x20|(brk?B:0))&static_cast<uint8_t>(brk?0xff:~B));p_|=I;pc_=static_cast<uint16_t>(read(vector)|read(vector+1)<<8);}

int Nes::step() {
 if(cpu_stall_) {int n=cpu_stall_;cpu_stall_=0;return n;}
 if(nmi_pending_) {nmi_pending_=false;interrupt(0xfffa,false);return 7;}
 uint8_t code=fetch(); auto ins=opcode_table()[code]; ++instructions_;
 if(ins.op==BAD) throw std::runtime_error("unsupported 6502 opcode at PC " + std::to_string(static_cast<uint16_t>(pc_-1)) + " bank " + std::to_string(prg_bank_&15) + ": " + std::to_string(code));
 int cycles=ins.cycles; uint16_t addr=0; bool crossed=false;
 switch(ins.mode) {
  case IMM: addr=pc_++;break; case ZP: addr=fetch();break;
  case ZPX: addr=static_cast<uint8_t>(fetch()+x_);break;case ZPY:addr=static_cast<uint8_t>(fetch()+y_);break;
  case ABS: addr=word();break;
  case ABX: {uint16_t base=word();addr=base+x_;crossed=(base&0xff00)!=(addr&0xff00);break;}
  case ABY: {uint16_t base=word();addr=base+y_;crossed=(base&0xff00)!=(addr&0xff00);break;}
  case IDX: {uint8_t z=static_cast<uint8_t>(fetch()+x_);addr=read(z)|read(static_cast<uint8_t>(z+1))<<8;break;}
  case IDY: {uint8_t z=fetch();uint16_t base=read(z)|read(static_cast<uint8_t>(z+1))<<8;addr=base+y_;crossed=(base&0xff00)!=(addr&0xff00);break;}
  case IND: addr=indirect(word());break;
  case REL: {int8_t offset=static_cast<int8_t>(fetch());addr=static_cast<uint16_t>(pc_+offset);break;}
  default:break;
 }
 uint8_t value=0;
 auto operand=[&](){return read(addr);};
 auto branch=[&](bool yes){if(yes){cycles+=1+((pc_&0xff00)!=(addr&0xff00));pc_=addr;}};
 switch(ins.op) {
  case ORA:a_|=operand();zn(a_);break;case AND:a_&=operand();zn(a_);break;
  case EOR:a_^=operand();zn(a_);break;case ADC:adc(operand());break;
  case STA:write(addr,a_);break;case LDA:a_=operand();zn(a_);break;
  case CMP:compare(a_,operand());break;case SBC:adc(operand()^0xff);break;
  case ASL:case ROL:case LSR:case ROR:
   value=ins.mode==ACC?a_:operand();
   if(ins.op==ASL){flag(C,value&0x80);value<<=1;}
   if(ins.op==ROL){bool old=p_&C;flag(C,value&0x80);value=static_cast<uint8_t>((value<<1)|old);}
   if(ins.op==LSR){flag(C,value&1);value>>=1;}
   if(ins.op==ROR){bool old=p_&C;flag(C,value&1);value=static_cast<uint8_t>((value>>1)|(old?0x80:0));}
   zn(value);if(ins.mode==ACC)a_=value;else write(addr,value);break;
  case STX:write(addr,x_);break;case LDX:x_=operand();zn(x_);break;
  case DEC:value=operand()-1;write(addr,value);zn(value);break;
  case INC:value=operand()+1;write(addr,value);zn(value);break;
  case BIT:value=operand();flag(Z,(a_&value)==0);flag(V,value&0x40);flag(N,value&0x80);break;
  case JMP:pc_=addr;break;
  case JSR: {uint16_t back=pc_-1;push(back>>8);push(back&255);pc_=addr;break;}
  case RTS: {uint8_t lo=pop(),hi=pop();pc_=static_cast<uint16_t>((lo|(hi<<8))+1);break;}
  case RTI: {p_=(pop()&~B)|0x20;uint8_t lo=pop(),hi=pop();pc_=static_cast<uint16_t>(lo|(hi<<8));break;}
  case BRK:++pc_;interrupt(0xfffe,true);break;
  case BPL:branch(!(p_&N));break;case BMI:branch(p_&N);break;
  case BVC:branch(!(p_&V));break;case BVS:branch(p_&V);break;
  case BCC:branch(!(p_&C));break;case BCS:branch(p_&C);break;
  case BNE:branch(!(p_&Z));break;case BEQ:branch(p_&Z);break;
  case CPY:compare(y_,operand());break;case CPX:compare(x_,operand());break;
  case LDY:y_=operand();zn(y_);break;case STY:write(addr,y_);break;
  case TAX:x_=a_;zn(x_);break;case TXA:a_=x_;zn(a_);break;
  case TAY:y_=a_;zn(y_);break;case TYA:a_=y_;zn(a_);break;
  case TSX:x_=sp_;zn(x_);break;case TXS:sp_=x_;break;
  case PHA:push(a_);break;case PLA:a_=pop();zn(a_);break;
  case PHP:push(p_|B|0x20);break;case PLP:p_=(pop()&~B)|0x20;break;
  case CLC:flag(C,false);break;case SEC:flag(C,true);break;
  case CLI:flag(I,false);break;case SEI:flag(I,true);break;
  case CLV:flag(V,false);break;case CLD:flag(D,false);break;case SED:flag(D,true);break;
  case INX:zn(++x_);break;case INY:zn(++y_);break;
  case DEX:zn(--x_);break;case DEY:zn(--y_);break;
  case NOP:break;default:break;
 }
 if(crossed && ins.op!=STA && ins.op!=ASL && ins.op!=ROL && ins.op!=LSR && ins.op!=ROR && ins.op!=DEC && ins.op!=INC && ins.op!=JMP && ins.op!=JSR) cycles++;
 return cycles;
}
void Nes::run_cycles(int count){while(count>0) count-=step();}
void Nes::render() {
 int scroll_x=((v_&31)<<3)+fine_x_, scroll_y=(((v_>>5)&31)<<3)|((v_>>12)&7);
 int base_table=(v_>>10)&3;
 for(int sy=0;sy<240;sy++) for(int sx=0;sx<256;sx++) {
  uint8_t palette_index=0;
  if(mask_&0x08) {
   int wx=(sx+scroll_x)&511,wy=(sy+scroll_y)%480;
   int nt=base_table^((wx>>8)&1)^(((wy/240)&1)<<1);
   int tile_x=(wx&255)>>3,tile_y=(wy%240)>>3;
   uint16_t base=0x2000+nt*0x400;
   uint8_t tile=ppu_read(base+tile_y*32+tile_x);
   uint8_t attr=ppu_read(base+0x3c0+(tile_y/4)*8+tile_x/4);
   int shift=((tile_y&2)<<1)|(tile_x&2);
   int pal=(attr>>shift)&3;
   uint16_t pattern=((control_&0x10)?0x1000:0)+tile*16+(wy&7);
   int bit=7-(wx&7);
   int color=((ppu_read(pattern)>>bit)&1)|(((ppu_read(pattern+8)>>bit)&1)<<1);
   if(color) palette_index=static_cast<uint8_t>(pal*4+color);
  }
  if((mask_&0x10) && (sx>=8 || (mask_&4))) {
   for(int s=63;s>=0;s--) {
    int oy=oam_[s*4]+1, height=(control_&0x20)?16:8;
    int row=sy-oy, col=sx-oam_[s*4+3];
    if(row<0||row>=height||col<0||col>=8) continue;
    uint8_t attr=oam_[s*4+2], tile=oam_[s*4+1];
    if(attr&0x80) row=height-1-row;
    if(attr&0x40) col=7-col;
    uint16_t pattern;
    if(height==16) pattern=((tile&1)?0x1000:0)+(tile&0xfe)*16+(row>=8?16:0)+(row&7);
    else pattern=((control_&8)?0x1000:0)+tile*16+row;
    int bit=7-col;
    int color=((ppu_read(pattern)>>bit)&1)|(((ppu_read(pattern+8)>>bit)&1)<<1);
    if(color && (!(attr&0x20)||palette_index==0)) palette_index=static_cast<uint8_t>(0x10+(attr&3)*4+color);
   }
  }
  pixels_[sy*256+sx]=0xff000000|rgb[ppu_read(0x3f00+palette_index)&63];
 }
}
int Nes::sprite_zero_hit() const {
 if((mask_&0x18)!=0x18)return -1;
 int sy0=oam_[0]+1,sx0=oam_[3],height=(control_&0x20)?16:8;
 int scroll_x=((v_&31)<<3)+fine_x_,scroll_y=(((v_>>5)&31)<<3)|((v_>>12)&7);
 int base_table=(v_>>10)&3;
 for(int row=0;row<height;row++) {
  int sy=sy0+row;if(sy<0||sy>=240)continue;
  int sprite_row=(oam_[2]&0x80)?height-1-row:row;
  uint8_t tile=oam_[1];
  uint16_t sprite_pattern=height==16?(((tile&1)?0x1000:0)+(tile&0xfe)*16+(sprite_row>=8?16:0)+(sprite_row&7)):
   (((control_&8)?0x1000:0)+tile*16+sprite_row);
  for(int col=0;col<8;col++) {
   int sx=sx0+col;if(sx<0||sx>=255)continue;
   if(sx<8 && (!(mask_&2)||!(mask_&4)))continue;
   int sprite_col=(oam_[2]&0x40)?7-col:col,bit=7-sprite_col;
   int sprite_pixel=((ppu_read(sprite_pattern)>>bit)&1)|(((ppu_read(sprite_pattern+8)>>bit)&1)<<1);
   if(!sprite_pixel)continue;
   int wx=(sx+scroll_x)&511,wy=(sy+scroll_y)%480;
   int nt=base_table^((wx>>8)&1)^(((wy/240)&1)<<1);
   int tile_x=(wx&255)>>3,tile_y=(wy%240)>>3;
   uint8_t bg_tile=ppu_read(0x2000+nt*0x400+tile_y*32+tile_x);
   uint16_t bg_pattern=((control_&0x10)?0x1000:0)+bg_tile*16+(wy&7);
   int bg_bit=7-(wx&7);
   int bg_pixel=((ppu_read(bg_pattern)>>bg_bit)&1)|(((ppu_read(bg_pattern+8)>>bg_bit)&1)<<1);
   if(bg_pixel)return sy;
  }
 }
 return -1;
}
void Nes::frame() {
 status_&=~0x40;
 int hit=sprite_zero_hit();
 int before=hit<0?27394:std::min(27394,(hit+1)*114);
 run_cycles(before);
 if(hit>=0)status_|=0x40;
 run_cycles(27394-before);
 status_|=0x80;
 if(control_&0x80)nmi_pending_=true;
 run_cycles(2273);
 render();
 status_&=~0x80;
 if(mask_&0x18)v_=t_;
}
std::vector<int16_t> Nes::audio_frame() {
 std::vector<int16_t> out(44100/60);
 constexpr double duty[]={0.125,0.25,0.5,0.75};
 constexpr int noise_period[]={4,8,16,32,64,96,128,160,202,254,380,508,762,1016,2034,4068};
 for(auto& sample:out) {
  double mix=0;
  for(int channel=0;channel<2;channel++) {
   int reg=channel*4, timer=apu_[reg+2]|((apu_[reg+3]&7)<<8);
   if(!(apu_[0x15]&(1<<channel))||timer<8)continue;
   double freq=1789773.0/(16.0*(timer+1));
   audio_phase_[channel]+=freq/44100.0;
   audio_phase_[channel]-=std::floor(audio_phase_[channel]);
   double wave=audio_phase_[channel]<duty[apu_[reg]>>6]?1.0:-1.0;
   mix+=wave*(apu_[reg]&15)*190;
  }
  int timer=apu_[0x0a]|((apu_[0x0b]&7)<<8);
  if((apu_[0x15]&4)&&timer>1) {
   audio_phase_[2]+=1789773.0/(32.0*(timer+1)*44100.0);
   audio_phase_[2]-=std::floor(audio_phase_[2]);
   mix+=(1.0-4.0*std::abs(audio_phase_[2]-0.5))*1400;
  }
  if(apu_[0x15]&8) {
   noise_phase_+=1789773.0/(noise_period[apu_[0x0e]&15]*44100.0);
   while(noise_phase_>=1.0) {
    noise_phase_-=1.0;
    int tap=(apu_[0x0e]&0x80)?6:1;
    noise_shift_=(noise_shift_>>1)|(((noise_shift_^(noise_shift_>>tap))&1)<<14);
   }
   mix+=(noise_shift_&1?-1.0:1.0)*(apu_[0x0c]&15)*120;
  }
  sample=static_cast<int16_t>(std::clamp(mix,-32768.0,32767.0));
 }
 return out;
}
