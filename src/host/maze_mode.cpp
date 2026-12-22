#include "maze_mode.hpp"
#include <algorithm>
#include <cstdio>
#include <queue>

namespace golgo::host {
namespace {
constexpr char alphabet[]="0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
struct Random {
 std::uint32_t state;
 unsigned next(unsigned limit) {state^=state<<13;state^=state>>17;state^=state<<5;return state%limit;}
};
unsigned checksum(std::uint32_t payload,unsigned difficulty) {
 std::uint32_t hash=2166136261u;
 for(unsigned i=0;i<4;++i) hash=(hash^((payload>>(8*i))&255))*16777619u;
 hash=(hash^difficulty)*16777619u;return (hash^(hash>>5)^(hash>>15))&31;
}
void edge(MazeFloorDefinition& f,unsigned x,unsigned y,unsigned d,unsigned kind) {
 auto& value=f.geometry[y*f.width+x];value=static_cast<std::uint8_t>((value&~(3u<<(2*d)))|(kind<<(2*d)));
}
std::vector<unsigned> distances(const MazeFloorDefinition& f,unsigned start,bool closed) {
 std::vector<unsigned> distance(f.width*f.height,~0u);std::queue<unsigned> queue;queue.push(start);distance[start]=0;
 while(!queue.empty()) {
  const auto at=queue.front();queue.pop();const unsigned x=at%f.width,y=at/f.width;
  for(unsigned d=0;d<4;++d) {
   const int nx=int(x)+dx[d],ny=int(y)+dy[d];if(nx<0 || ny<0 || nx>=int(f.width) || ny>=int(f.height) || f.edge(x,y,d)!=0) continue;
   if(closed && std::any_of(f.encounters.begin(),f.encounters.end(),[&](const auto& e){return (e.type&63)==3 && ((e.x==x && e.y==y && e.facing==d) || (e.x==nx && e.y==ny && e.facing==(d^2)));})) continue;
   const unsigned next=ny*f.width+nx;if(distance[next]!=~0u) continue;distance[next]=distance[at]+1;queue.push(next);
  }
 }
 return distance;
}
}
std::string maze_password(const MazeSelection& s) {
 const unsigned difficulty=static_cast<unsigned>(s.difficulty);if(difficulty>2 || s.stock>17 || s.stock< -1) return {};
 const std::uint32_t payload=s.stock>=0 ? 0x1000000u+static_cast<unsigned>(s.stock) : s.generation>=3 ? 0x1400000u|(s.seed&0x3fffff) : s.generation==2 ? 0x1800000u|(s.seed&0x7fffff) : s.seed&0xffffff;
 std::uint32_t bits=(payload<<5)|checksum(payload,difficulty);std::string code="N-000-000";code[0]="ENH"[difficulty];
 constexpr unsigned positions[]{2,3,4,6,7,8};for(int i=5;i>=0;--i){code[positions[i]]=alphabet[bits&31];bits>>=5;}return code;
}
bool parse_maze_password(const std::string& text,MazeSelection& result) {
 std::string code;for(char c:text){if(c=='-' || c==' ')continue;if(c>='a' && c<='z')c-=32;code+=c;}
 if(code.size()!=7) return false;
 unsigned difficulty=code[0]=='E' ? 0 : code[0]=='N' ? 1 : code[0]=='H' ? 2 : 3;
 if(difficulty==3)return false;
 std::uint32_t bits=0;for(unsigned i=1;i<7;++i){const auto* found=std::find(alphabet,alphabet+32,code[i]);if(found==alphabet+32)return false;bits=(bits<<5)|static_cast<unsigned>(found-alphabet);}
 const auto payload=bits>>5;if(checksum(payload,difficulty)!=(bits&31))return false;
 const bool rooms=(payload&0x1c00000)==0x1400000,modern=(payload&0x1800000)==0x1800000,stock=(payload&0x1000000) && !modern && !rooms;
 if(stock && (payload&0xffffff)>17)return false;
 MazeSelection next;next.difficulty=static_cast<MazeDifficulty>(difficulty);next.seed=payload&(rooms ? 0x3fffff : modern ? 0x7fffff : 0xffffff);next.stock=stock ? int(next.seed) : -1;next.generation=rooms ? 3 : modern ? 2 : 1;result=next;return true;
}
MazeDefinition generate_maze_v1(MazeSelection selection) {
 selection.stock=-1;selection.seed&=0xffffff;MazeDefinition maze;maze.selection=selection;
 const unsigned difficulty=std::min(2u,static_cast<unsigned>(selection.difficulty)),side=6+2*difficulty,floors=1u<<difficulty;
 Random random{selection.seed^0xa53719d3u};std::array<unsigned,7> palettes{0,1,2,3,4,5,6};
 for(unsigned i=7;i>1;--i)std::swap(palettes[i-1],palettes[random.next(i)]);
 for(unsigned floor=0;floor<floors;++floor) {
  MazeFloorDefinition f;f.width=f.height=side;f.palette=palettes[floor];f.start_y=side-1;f.geometry.fill(0x55);
  std::vector<bool> visited(side*side);std::vector<unsigned> stack{(side-1)*side};visited[stack[0]]=true;
  while(!stack.empty()) {
   const auto at=stack.back();const unsigned x=at%side,y=at/side;std::array<unsigned,4> choices{};unsigned count=0;
   for(unsigned d=0;d<4;++d){const int nx=int(x)+dx[d],ny=int(y)+dy[d];if(nx>=0 && ny>=0 && nx<int(side) && ny<int(side) && !visited[ny*side+nx])choices[count++]=d;}
   if(!count){stack.pop_back();continue;}const auto d=choices[random.next(count)];const unsigned nx=x+dx[d],ny=y+dy[d];
   edge(f,x,y,d,0);edge(f,nx,ny,d^2,0);visited[ny*side+nx]=true;stack.push_back(ny*side+nx);
  }
  const auto distance=distances(f,f.start_y*side,false);const unsigned last=static_cast<unsigned>(std::max_element(distance.begin(),distance.end())-distance.begin());f.end_x=last%side;f.end_y=last/side;
  for(unsigned d=0;d<4;++d)if(f.edge(f.end_x,f.end_y,d)==1){f.end_facing=d;break;}
  edge(f,f.end_x,f.end_y,f.end_facing,3);if(floor)edge(f,0,f.start_y,2,3);
  const unsigned traps=2+4*difficulty,enemies=3+5*difficulty;
  std::vector<unsigned> cells;for(unsigned i=0;i<side*side;++i)if(i!=last && i!=f.start_y*side)cells.push_back(i);
  for(unsigned i=static_cast<unsigned>(cells.size());i>1;--i)std::swap(cells[i-1],cells[random.next(i)]);
  for(unsigned i=0;i<traps;++i) {
   const unsigned at=cells[i],x=at%side,y=at/side;unsigned d=0;for(;d<4;++d)if(f.edge(x,y,d)==0)break;
   if(d==4)continue;
   f.encounters.push_back({std::uint8_t(x),std::uint8_t(y),std::uint8_t(d),std::uint8_t(i%2 ? 0xd6 : 0xc3)});
  }
  // Every cell has non-trap resupply views. The adapter activates them only
  // when grenades are empty. This makes a
  // renewable grenade enemy available in every component cut off by slabs.
  for(unsigned i=0;i<enemies;++i){
   const auto at=cells[traps+i];std::array<unsigned,4> approaches{};unsigned count=0;
   for(unsigned d=0;d<4;++d)if(f.edge(at%side,at/side,d)==0)approaches[count++]=d;
   f.encounters.push_back({std::uint8_t(at%side),std::uint8_t(at/side),std::uint8_t(approaches[random.next(count)]),0xd1});
  }
  f.level=floor;
  f.portals.push_back({f.end_x,f.end_y,f.end_facing,MazeConnection::Door,floor+1<floors ? int(floor+1) : -1,0,side-1,0});
  if(floor+1==floors)f.portals.back().kind=MazeConnection::Exit;
  if(floor){const auto& previous=maze.floors.back();f.portals.push_back({0,side-1,2,MazeConnection::Door,int(floor-1),previous.end_x,previous.end_y,previous.end_facing^2});}
  maze.floors.push_back(std::move(f));
 }
 return maze;
}
MazeDefinition generate_maze(MazeSelection selection) {
 if(selection.generation<2)return generate_maze_v1(selection);
 selection.seed&=selection.generation>=3 ? 0x3fffff : 0x7fffff;selection.stock=-1;MazeDefinition maze;maze.selection=selection;
 const unsigned difficulty=std::min(2u,static_cast<unsigned>(selection.difficulty)),side=6+2*difficulty;
 const std::vector<unsigned> route=difficulty==0 ? std::vector<unsigned>{0} : difficulty==1 ? std::vector<unsigned>{0,1,2} : std::vector<unsigned>{0,1,2,1,2,3,4,5};
 const unsigned zones=difficulty==0 ? 1 : difficulty==1 ? 3 : 6;
 Random random{selection.seed^0x62af17d9u};std::array<unsigned,7> colors{0,1,2,3,4,5,6};
 for(unsigned i=7;i>1;--i)std::swap(colors[i-1],colors[random.next(i)]);
 const auto divided=[&](unsigned z){return difficulty==2 && (z==1 || z==2);};
 const auto component=[&](unsigned z,unsigned x){return divided(z) && x>=side/2 ? 1u : 0u;};
 for(unsigned z=0;z<zones;++z) {
  MazeFloorDefinition f;f.width=f.height=side;f.level=difficulty==1 ? (z==2 ? 1 : 0) : z/2;f.segment=difficulty==1 ? (z==1 ? 1 : 0) : z%2;
  f.palette=colors[f.level];f.start_y=side-1;f.geometry.fill(0x55);
  for(unsigned region=0;region<(divided(z) ? 2u : 1u);++region) {
   const unsigned left=region*side/2,right=divided(z) ? left+side/2 : side;
   std::vector<bool> visited(side*side);std::vector<unsigned> stack{(side-1)*side+left};visited[stack[0]]=true;
   while(!stack.empty()) {
    const auto at=stack.back();const unsigned x=at%side,y=at/side;std::array<unsigned,4> choices{};unsigned count=0;
    for(unsigned d=0;d<4;++d){const int nx=int(x)+dx[d],ny=int(y)+dy[d];if(nx>=int(left) && nx<int(right) && ny>=0 && ny<int(side) && !visited[ny*side+nx])choices[count++]=d;}
    if(!count){stack.pop_back();continue;}const auto d=choices[random.next(count)];const unsigned nx=x+dx[d],ny=y+dy[d];
    edge(f,x,y,d,0);edge(f,nx,ny,d^2,0);visited[ny*side+nx]=true;stack.push_back(ny*side+nx);
   }
  }
  maze.floors.push_back(std::move(f));
 }
 struct Visit {unsigned zone,region,entry;};std::vector<Visit> visits;std::array<unsigned,6> occurrences{};
 for(auto z:route)visits.push_back({z,occurrences[z]++,0});
 visits[0].entry=(side-1)*side;
 const auto reserved=[&](unsigned z,unsigned cell) {
  if(z==0 && cell==(side-1)*side)return true;
  const auto& f=maze.floors[z];return std::any_of(f.portals.begin(),f.portals.end(),[&](const auto& p){return p.y*side+p.x==cell;});
 };
 const auto choose=[&](const Visit& visit,int exterior,int row)->std::array<unsigned,3> {
  const auto& f=maze.floors[visit.zone];const auto distance=distances(f,visit.entry,false);
  std::array<unsigned,3> best{};unsigned score=0;
  for(unsigned at=0;at<side*side;++at)if(component(visit.zone,at%side)==visit.region && !reserved(visit.zone,at) && (row<0 || at/side==unsigned(row)))
   for(unsigned d=0;d<4;++d)if(f.edge(at%side,at/side,d)==1) {
    const int nx=int(at%side)+dx[d],ny=int(at/side)+dy[d];const bool outside=nx<0 || ny<0 || nx>=int(side) || ny>=int(side);
    if(exterior>=0 && (!outside || d!=unsigned(exterior)))continue;
    if(exterior==-2 && !outside)continue;
    if(selection.generation>=3 && exterior==-1){unsigned passages=0;for(unsigned direction=0;direction<4;++direction)passages+=f.edge(at%side,at/side,direction)==0;if(passages!=1)continue;}
    const unsigned value=(distance[at]==~0u ? 1 : distance[at]+1)*256+random.next(256);
    if(value>score){score=value;best={at%side,at/side,d};}
   }
  return best;
 };
 for(unsigned i=0;i+1<visits.size();++i) {
  auto& from=visits[i];auto& to=visits[i+1];auto& a=maze.floors[from.zone];auto& b=maze.floors[to.zone];
  const bool adjacent=a.level==b.level;const auto p=choose(from,adjacent ? 1 : -1,-1);
  // Adjacent segments line up across their east/west exterior boundaries.
  const auto q=choose(to,adjacent ? 3 : -1,adjacent ? int(p[1]) : -1);
  const auto kind=adjacent ? MazeConnection::Door : a.level<b.level ? MazeConnection::LadderUp : MazeConnection::LadderDown;
  a.portals.push_back({p[0],p[1],p[2],kind,int(to.zone),q[0],q[1],q[2]^2});
  b.portals.push_back({q[0],q[1],q[2],adjacent ? MazeConnection::Door : kind==MazeConnection::LadderUp ? MazeConnection::LadderDown : MazeConnection::LadderUp,int(from.zone),p[0],p[1],p[2]^2});
  edge(a,p[0],p[1],p[2],adjacent ? 3 : 2);edge(b,q[0],q[1],q[2],adjacent ? 3 : 2);
  a.end_x=p[0];a.end_y=p[1];a.end_facing=p[2];to.entry=q[1]*side+q[0];
 }
 const auto exit=choose(visits.back(),-2,-1);auto& last=maze.floors.back();
 last.end_x=exit[0];last.end_y=exit[1];last.end_facing=exit[2];last.portals.push_back({exit[0],exit[1],exit[2],MazeConnection::Exit});edge(last,exit[0],exit[1],exit[2],3);
 // Falls are optional detours. A carved eight-cell ring connects every
 // approach around the trap cell without crossing it or another region.
 for(unsigned z=0;z<zones;++z)if(maze.floors[z].level && (z+1==zones || maze.floors[z+1].level!=maze.floors[z].level)) {
  auto& f=maze.floors[z];unsigned trap=~0u;
  for(unsigned y=1;y+1<side && trap==~0u;++y)for(unsigned x=1;x+1<side;++x) {
   bool free=true;for(int oy=-1;oy<=1;++oy)for(int ox=-1;ox<=1;++ox)if(reserved(z,(y+oy)*side+x+ox))free=false;
   if(free){trap=y*side+x;break;}
  }
  if(trap==~0u)continue;
  const unsigned x=trap%side,y=trap/side;
  const int rx[]{-1,0,1,1,1,0,-1,-1},ry[]{-1,-1,-1,0,1,1,1,0};
  for(unsigned i=0;i<8;++i){const unsigned j=(i+1)%8;const unsigned d=rx[j]>rx[i] ? 1 : rx[j]<rx[i] ? 3 : ry[j]>ry[i] ? 2 : 0;edge(f,x+rx[i],y+ry[i],d,0);edge(f,x+rx[j],y+ry[j],d^2,0);}
  unsigned at=0;while(visits[at].zone!=z)++at;unsigned lower=at;while(lower && maze.floors[visits[lower].zone].level>=f.level)--lower;
  const auto& target=visits[lower];f.portals.push_back({x,y,0,MazeConnection::Fall,int(target.zone),target.entry%side,target.entry/side,0});
  f.encounters.push_back({std::uint8_t(x),std::uint8_t(y),255,0xc5});
 }
 if(selection.generation>=3)for(unsigned z=0;z<zones;++z){
  auto& f=maze.floors[z];const auto portals=f.portals;
  for(const auto& ladder:portals)if(ladder.kind==MazeConnection::LadderUp || ladder.kind==MazeConnection::LadderDown){
   // Ladder endpoints are leaves of their corridor tree. Enclosing the leaf
   // behind a paired door preserves every other route in the region.
   for(unsigned d=0;d<4;++d)if(f.edge(ladder.x,ladder.y,d)==0){
    const unsigned nx=ladder.x+dx[d],ny=ladder.y+dy[d];
    edge(f,ladder.x,ladder.y,d,3);edge(f,nx,ny,d^2,3);
    f.portals.push_back({ladder.x,ladder.y,d,MazeConnection::InteriorDoor,int(z),nx,ny,d});
    f.portals.push_back({nx,ny,d^2,MazeConnection::InteriorDoor,int(z),ladder.x,ladder.y,d^2});break;
   }
  }
  std::vector<std::array<unsigned,3>> doors;
  for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)for(unsigned d:{1u,2u})if(!f.edge(x,y,d)){
   const unsigned nx=x+dx[d],ny=y+dy[d];if(!reserved(z,y*side+x) && !reserved(z,ny*side+nx))doors.push_back({x,y,d});
  }
  for(unsigned i=unsigned(doors.size());i>1;--i)std::swap(doors[i-1],doors[random.next(i)]);
  unsigned added=0;for(const auto& door:doors){const auto x=door[0],y=door[1],d=door[2];const unsigned nx=x+dx[d],ny=y+dy[d];if(reserved(z,y*side+x) || reserved(z,ny*side+nx))continue;
   edge(f,x,y,d,3);edge(f,nx,ny,d^2,3);f.portals.push_back({x,y,d,MazeConnection::InteriorDoor,int(z),nx,ny,d});f.portals.push_back({nx,ny,d^2,MazeConnection::InteriorDoor,int(z),x,y,d^2});if(++added==difficulty+1)break;
  }
 }
 for(unsigned z=0;z<zones;++z) {
  auto& f=maze.floors[z];std::vector<unsigned> cells;
  for(unsigned at=0;at<side*side;++at)if(!reserved(z,at))cells.push_back(at);
  for(unsigned i=unsigned(cells.size());i>1;--i)std::swap(cells[i-1],cells[random.next(i)]);
  const unsigned traps=2+4*difficulty,enemies=3+5*difficulty;
  for(unsigned i=0;i<traps+enemies;++i) {
   const auto at=cells[i];std::array<unsigned,4> approaches{};unsigned count=0;for(unsigned d=0;d<4;++d)if(!f.edge(at%side,at/side,d))approaches[count++]=d;
   const unsigned d=approaches[random.next(count)];f.encounters.push_back({std::uint8_t(at%side),std::uint8_t(at/side),std::uint8_t(d),std::uint8_t(i>=traps ? 0xd1 : i%2 ? 0xd6 : 0xc3)});
  }
 }
 // The original goggles pickup is offered in the initial view, before any
 // laser encounter. Acquiring it still requires the player's A interaction.
 maze.floors[0].encounters.push_back({0,std::uint8_t(side-1),0,0xcf});return maze;
}
bool validate_maze_v1(const MazeDefinition& maze,std::string& error) {
 if(maze.floors.empty() || maze.floors.size()>4){error="INVALID FLOOR COUNT";return false;}unsigned palettes=0;
 for(const auto& f:maze.floors) {
  if(!f.width || !f.height || f.width>16 || f.height>16 || f.start_x>=f.width || f.start_y>=f.height || f.end_x>=f.width || f.end_y>=f.height || f.end_facing>3 || f.palette>=7 || (palettes&(1u<<f.palette))){error="INVALID FLOOR OR REPEATED PALETTE";return false;}
  palettes|=1u<<f.palette;const auto distance=distances(f,f.start_y*f.width+f.start_x,false);
  if(std::find(distance.begin(),distance.end(),~0u)!=distance.end() || f.edge(f.end_x,f.end_y,f.end_facing)!=3){error="DISCONNECTED MAZE OR MISSING EXIT";return false;}
  for(const auto& e:f.encounters)if(e.x>=f.width || e.y>=f.height || (e.facing!=255 && e.facing>3)){error="INVALID ENCOUNTER";return false;}
  // With all slabs closed, every component must have a view that is neither
  // a slab nor a laser. That reserved view hosts renewable grenade supplies.
  for(unsigned cell=0;cell<f.width*f.height;++cell) {
   const auto reachable=distances(f,cell,true);bool supply=false;
   for(unsigned at=0;at<reachable.size() && !supply;++at)if(reachable[at]!=~0u)
    for(unsigned d=0;d<4;++d)if(std::none_of(f.encounters.begin(),f.encounters.end(),[&](const auto& e){return e.x==at%f.width && e.y==at/f.width && e.facing==d;})){supply=true;break;}
   if(!supply){error="DROP WALL COMPONENT LACKS GRENADE SUPPLY";return false;}
  }
 }
 error.clear();return true;
}
bool validate_maze(const MazeDefinition& maze,std::string& error) {
 if(maze.selection.generation<2)return validate_maze_v1(maze,error);
 const auto fail=[&](const char* message){error=message;return false;};
 if(maze.floors.empty() || maze.floors.size()>8)return fail("INVALID ZONE COUNT");
 std::array<int,7> colors;colors.fill(-1);unsigned used=0,exits=0;
 const auto fall_cell=[](const MazeFloorDefinition& f,unsigned at){return std::any_of(f.portals.begin(),f.portals.end(),[&](const auto& p){return p.kind==MazeConnection::Fall && p.y*f.width+p.x==at;});};
 for(unsigned z=0;z<maze.floors.size();++z) {
  const auto& f=maze.floors[z];if(!f.width || !f.height || f.width>16 || f.height>16 || f.palette>=7 || f.level>=7 || f.start_x>=f.width || f.start_y>=f.height)return fail("INVALID ZONE");
  if(colors[f.level]<0){if(used&(1u<<f.palette))return fail("REPEATED FLOOR COLOR");colors[f.level]=int(f.palette);used|=1u<<f.palette;}
  else if(colors[f.level]!=int(f.palette))return fail("INCONSISTENT FLOOR COLOR");
  for(const auto& p:f.portals) {
   if(p.x>=f.width || p.y>=f.height || p.facing>3)return fail("INVALID PORTAL POSE");
   const int nx=int(p.x)+dx[p.facing],ny=int(p.y)+dy[p.facing];
   if(p.kind!=MazeConnection::Fall && f.edge(p.x,p.y,p.facing)!=((p.kind==MazeConnection::LadderUp || p.kind==MazeConnection::LadderDown) ? 2u : 3u))return fail("PORTAL NOT PRESENT IN NATIVE GEOMETRY");
   if((p.kind==MazeConnection::Door || p.kind==MazeConnection::Exit) && nx>=0 && ny>=0 && nx<int(f.width) && ny<int(f.height))return fail("INTERIOR EXIT DOOR");
   if(p.kind==MazeConnection::Exit){++exits;if(p.destination!=-1)return fail("INVALID EXIT");continue;}
   if(p.destination<0 || unsigned(p.destination)>=maze.floors.size())return fail("INVALID PORTAL DESTINATION");
   const auto& to=maze.floors[p.destination];if(p.target_x>=to.width || p.target_y>=to.height || p.target_facing>3)return fail("INVALID ARRIVAL");
   if(p.kind!=MazeConnection::Fall && std::none_of(to.portals.begin(),to.portals.end(),[&](const auto& reverse){return reverse.x==p.target_x && reverse.y==p.target_y && reverse.facing==(p.target_facing^2) && reverse.destination==int(z) && reverse.target_x==p.x && reverse.target_y==p.y && reverse.target_facing==(p.facing^2);}))return fail("PORTAL HAS NO RETURN ROUTE");
   if(p.kind==MazeConnection::Door && f.level!=to.level)return fail("VERTICAL DOOR");
   if(p.kind==MazeConnection::InteriorDoor && (p.destination!=int(z) || int(p.target_x)!=nx || int(p.target_y)!=ny || p.target_facing!=p.facing || f.edge(p.x,p.y,p.facing)!=3 || to.edge(p.target_x,p.target_y,p.facing^2)!=3))return fail("INVALID INTERIOR DOOR");
   if(p.kind==MazeConnection::LadderUp && to.level!=f.level+1)return fail("INVALID UP LADDER");
   if(p.kind==MazeConnection::LadderDown && f.level!=to.level+1)return fail("INVALID DOWN LADDER");
   if(p.kind==MazeConnection::Fall && to.level>=f.level)return fail("FALL DOES NOT DESCEND");
   if(maze.selection.generation>=3 && (p.kind==MazeConnection::LadderUp || p.kind==MazeConnection::LadderDown)){
    unsigned doors=0,walls=0,ladders=0;for(unsigned d=0;d<4;++d){const auto value=f.edge(p.x,p.y,d);doors+=value==3;walls+=value==1;ladders+=value==2;}
    if(doors!=1 || walls!=2 || ladders!=1)return fail("LADDER ROOM IS NOT ENCLOSED");
   }
  }
  for(const auto& e:f.encounters)if(e.x>=f.width || e.y>=f.height || (e.facing>3 && e.facing!=255))return fail("INVALID ENCOUNTER");
  // A player blocked by a slab can turn in place. Reserve at least one
  // non-portal, non-trap view in each cell for renewable grenade supplies.
  for(unsigned at=0;at<f.width*f.height;++at)if(!fall_cell(f,at)) {
   bool supply=false;
   for(unsigned d=0;d<4;++d) {
    const bool portal=std::any_of(f.portals.begin(),f.portals.end(),[&](const auto& p){return p.y*f.width+p.x==at && p.facing==d;});
    const bool trap=std::any_of(f.encounters.begin(),f.encounters.end(),[&](const auto& e){return e.y*f.width+e.x==at && (e.facing==d || e.facing==255) && e.type!=0xd1;});
    supply|=!portal && !trap;
   }
   if(!supply)return fail("CELL LACKS GRENADE SUPPLY VIEW");
  }
 }
 if(exits!=1)return fail("MISSING OR DUPLICATE FINAL EXIT");
 const auto reach=[&](bool block_lasers) {
  std::vector<bool> seen(maze.floors.size()*256);std::queue<unsigned> queue;
  const auto& first=maze.floors[0];const unsigned start=first.start_y*first.width+first.start_x;seen[start]=true;queue.push(start);
  const auto add=[&](unsigned z,unsigned at){const auto& f=maze.floors[z];if(fall_cell(f,at))return;if(block_lasers && std::any_of(f.encounters.begin(),f.encounters.end(),[&](const auto& e){return (e.type&63)==0x16 && e.y*f.width+e.x==at;}))return;const unsigned key=z*256+at;if(!seen[key]){seen[key]=true;queue.push(key);}};
  while(!queue.empty()) {
   const auto key=queue.front();queue.pop();const unsigned z=key/256,at=key%256;const auto& f=maze.floors[z];const unsigned x=at%f.width,y=at/f.width;
   for(unsigned d=0;d<4;++d)if(!f.edge(x,y,d)){const int nx=int(x)+dx[d],ny=int(y)+dy[d];if(nx>=0 && ny>=0 && nx<int(f.width) && ny<int(f.height))add(z,ny*f.width+nx);}
   for(const auto& p:f.portals)if(p.x==x && p.y==y && p.destination>=0 && p.kind!=MazeConnection::Fall)add(unsigned(p.destination),p.target_y*maze.floors[p.destination].width+p.target_x);
  }
  return seen;
 };
 const auto seen=reach(false),safe=reach(true);bool goggles=false;
 for(unsigned z=0;z<maze.floors.size();++z) {
  const auto& f=maze.floors[z];
  for(unsigned at=0;at<f.width*f.height;++at)if(!fall_cell(f,at) && !seen[z*256+at])return fail("NO ROUTE AROUND FALL OR DISCONNECTED ZONE");
  for(const auto& e:f.encounters)if((e.type&63)==0x0f && safe[z*256+e.y*f.width+e.x])goggles=true;
 }
 if(!goggles)return fail("GOGGLES REQUIRE CROSSING A LASER");
 error.clear();return true;
}
std::string maze_time(std::uint64_t frames) {
 // NTSC machine time, independent of display refresh and paused wall time.
 const auto centiseconds=frames*100000/60099;char text[40];std::snprintf(text,sizeof(text),"%02llu:%02llu.%02llu",static_cast<unsigned long long>(centiseconds/6000),static_cast<unsigned long long>(centiseconds/100%60),static_cast<unsigned long long>(centiseconds%100));return text;
}
}
