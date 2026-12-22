#include "checkpoint_codec.hpp"
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace golgo13::native {
namespace {
#include "checkpoint_fields.inc"
constexpr std::array<std::uint8_t,8> magic{'G','1','3','N','S','A','V',0};
constexpr std::size_t header_bytes=36;
struct InvalidSave : std::runtime_error {using std::runtime_error::runtime_error;};
std::uint32_t crc32(const std::uint8_t* bytes,std::size_t count) {
    std::uint32_t crc=0xFFFFFFFFu;
    for(std::size_t i=0;i<count;++i) {
        crc^=bytes[i];
        for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^(0xEDB88320u& (0u-(crc&1)));
    }
    return ~crc;
}
template<class T> constexpr bool spill=std::is_same_v<T,decomp::AudioStackSpillState> ||
    std::is_same_v<T,decomp::EncounterPaletteSpill> || std::is_same_v<T,decomp::EncounterCaptureSpill>;
class Writer {
public:
    std::vector<std::uint8_t> bytes;
    void integer(std::uint64_t value,unsigned count) {
        if(bytes.size()+count>maximum_native_save_bytes)throw InvalidSave("SAVE TOO LARGE");
        for(unsigned i=0;i<count;++i)bytes.push_back(static_cast<std::uint8_t>(value>>(8*i)));
    }
    template<class T,std::size_t N> void operator()(std::array<T,N>& values){for(auto& value:values)(*this)(value);}
    template<class T,std::size_t N> void operator()(T (&values)[N]){for(auto& value:values)(*this)(value);}
    template<class T> void operator()(std::optional<T>& value) {
        integer(value.has_value(),1);if(value)(*this)(*value);
    }
    template<class T> void operator()(T& value) {
        if constexpr(std::is_same_v<T,bool>)integer(value,1);
        else if constexpr(std::is_enum_v<T>)integer(static_cast<std::underlying_type_t<T>>(value),sizeof(std::underlying_type_t<T>));
        else if constexpr(std::is_integral_v<T>)integer(value,std::is_same_v<T,unsigned> ? 4 : sizeof(T));
        else if constexpr(std::is_same_v<T,float>) {
            static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"Native saves require IEEE binary32");
            std::uint32_t bits;std::memcpy(&bits,&value,4);integer(bits,4);
        } else if constexpr(spill<T>) {
            std::uint16_t count=0;value.for_each_byte([&](auto,auto){++count;});integer(count,2);
            value.for_each_byte([&](auto address,auto byte){integer(address,2);integer(byte,1);});
        } else fields(*this,value);
    }
};
class Reader {
public:
    const std::vector<std::uint8_t>& bytes;std::size_t at=0;
    std::uint64_t integer(unsigned count) {
        if(count>8 || at>bytes.size() || count>bytes.size()-at)throw InvalidSave("TRUNCATED SAVE");
        std::uint64_t value=0;
        for(unsigned i=0;i<count;++i)value|=std::uint64_t(bytes[at++])<<(8*i);
        return value;
    }
    bool boolean() {const auto v=integer(1);if(v>1)throw InvalidSave("INVALID BOOLEAN");return v!=0;}
    template<class T,std::size_t N> void operator()(std::array<T,N>& values){for(auto& value:values)(*this)(value);}
    template<class T,std::size_t N> void operator()(T (&values)[N]){for(auto& value:values)(*this)(value);}
    template<class T> void operator()(std::optional<T>& value) {
        if(boolean()){value=T{};(*this)(*value);}else value.reset();
    }
    template<class T> void operator()(T& value) {
        if constexpr(std::is_same_v<T,bool>)value=boolean();
        else if constexpr(std::is_enum_v<T>)value=static_cast<T>(integer(sizeof(std::underlying_type_t<T>)));
        else if constexpr(std::is_integral_v<T>) {
            const auto v=integer(std::is_same_v<T,unsigned> ? 4 : sizeof(T));
            if(v>std::numeric_limits<T>::max())throw InvalidSave("INTEGER OUT OF RANGE");
            value=static_cast<T>(v);
        } else if constexpr(std::is_same_v<T,float>) {
            const auto bits=static_cast<std::uint32_t>(integer(4));std::memcpy(&value,&bits,4);
        } else if constexpr(spill<T>) {
            const auto count=integer(2);
            constexpr unsigned first=std::is_same_v<T,decomp::AudioStackSpillState> ? 0 :
                std::is_same_v<T,decomp::EncounterPaletteSpill> ? 0x0460 : 0x0488;
            constexpr unsigned last=std::is_same_v<T,decomp::AudioStackSpillState> ? 0x07FF :
                std::is_same_v<T,decomp::EncounterPaletteSpill> ? 0x0542 : 0x053F;
            if(count>last-first+1)throw InvalidSave("TOO MANY RETAINED BYTES");
            value=T{};unsigned previous=0;
            for(unsigned i=0;i<count;++i) {
                const auto address=static_cast<std::uint16_t>(integer(2));
                const auto byte=static_cast<std::uint8_t>(integer(1));
                if(address<first || address>last || (i && address<=previous))throw InvalidSave("INVALID RETAINED ADDRESS");
                value.retain(address,byte);previous=address;
            }
        } else fields(*this,value);
    }
};
bool valid_state(const FrameCheckpoint& state) {
    if(state.audio_presentation && !state.audio_presentation->valid())return false;
    const auto& m=state.memory.mapper;
    if(m.control>31 || m.chr_zero>31 || m.chr_one>31 || m.program>31 || !m.serial_shift || m.serial_shift>31 ||
       !state.session.execution.initialized || state.session.execution.faulted || state.devices.audio_fraction>=600988)return false;
    if(!state.valid_maze_run() || !state.session.scene.sprites.projectiles.valid() || !state.session.scene.sprites.flight.valid())return false;
    decomp::NativePpuMemory video;decomp::NativePpuRegisters registers;PsgAudio audio;
    return decomp::valid_enemy_damage(state.session.scene) && state.session.scene.room_code_zero_action.wide_spawns.valid() && decomp::valid_maze_wall_progress(state.session.scene.maze) && video.restore(state.devices.video) &&
        registers.restore(state.devices.registers) && audio.restore(state.devices.sound);
}
}

std::vector<std::uint8_t> encode_checkpoint(const FrameCheckpoint& state,const SaveAssetIdentity& assets) {
    if(!state.maze_run_selection && (state.session.scene.maze.scenario_portal || state.session.scene.maze.scenario_completed ||
       state.maze_run_progress.frames || state.maze_run_progress.entered || state.maze_run_progress.finished || state.maze_run_progress.won))
        throw InvalidSave("SCENARIO STATE WITHOUT GENERATED MAZE");
    if(!valid_state(state))throw InvalidSave("INVALID NATIVE CHECKPOINT");
    if(state.audio_presentation) {
        auto canonical=state;canonical.audio_presentation.reset();
        const auto inner=encode_checkpoint(canonical,assets);
        const auto& presentation=*state.audio_presentation;
        const auto size=4+inner.size()+1+4+presentation.bytes.size();
        if(size+header_bytes>maximum_native_save_bytes)throw InvalidSave("SAVE TOO LARGE");
        Writer payload;payload.integer(inner.size(),4);
        payload.bytes.insert(payload.bytes.end(),inner.begin(),inner.end());
        payload.integer(static_cast<unsigned>(presentation.mode),1);
        payload.integer(presentation.bytes.size(),4);
        payload.bytes.insert(payload.bytes.end(),presentation.bytes.begin(),presentation.bytes.end());
        Writer result;for(auto byte:magic)result.integer(byte,1);
        result.integer(12,4);result.integer(payload.bytes.size(),4);
        result.integer(crc32(payload.bytes.data(),payload.bytes.size()),4);
        for(auto hash:assets)result.integer(hash,8);
        result.bytes.insert(result.bytes.end(),payload.bytes.begin(),payload.bytes.end());
        return result.bytes;
    }
    Writer payload;
    // Writer visits fields by reference but never mutates them.
    fields(payload,const_cast<FrameCheckpoint&>(state));
    decomp::visit_enemy_damage(state.session.scene,[&](const decomp::EnemyDamageState& value){
        payload.integer(value.half_damage,1);payload.integer(value.expected_health,1);payload.integer(value.type,1);
    });
    Writer result;for(auto byte:magic)result.integer(byte,1);
    for(auto& history:const_cast<FrameCheckpoint&>(state).session.scene.audio.pulse_restart_history) {
        payload(history.registers);payload(history.stream);payload(history.remaining);payload(history.active);payload(history.valid);
    }
    const auto& maze=state.session.scene.maze;
    const auto walls_begin=payload.bytes.size();
    payload.integer(maze.destroyed_walls.edges().size(),2);
    for(const auto& edge:maze.destroyed_walls.edges()) {
        payload.integer(edge.floor,2);payload.integer(edge.x,1);payload.integer(edge.y,1);payload.integer(edge.axis,1);
    }
    payload.integer(bool(maze.painted_breach),1);
    if(maze.painted_breach) {
        const auto& pose=*maze.painted_breach;
        payload.integer(pose.floor,2);payload.integer(pose.x,1);payload.integer(pose.y,1);payload.integer(pose.facing,1);
    }
    payload.integer(payload.bytes.size()-walls_begin+2,2); // Explicit extension length/footer.
    std::vector<std::uint8_t> exploration;
    if(state.maze_exploration && !state.maze_exploration->floors().empty())exploration=state.maze_exploration->serialize();
    if(exploration.size()>MazeSurvey::maximum_bytes)throw InvalidSave("MAZE MAP TOO LARGE");
    payload.integer(exploration.size(),2);
    for(auto byte:exploration)payload.integer(byte,1);
    payload.integer(exploration.size()+4,2);
    std::vector<std::uint8_t> overworld;
    if(state.overworld_exploration && !state.overworld_exploration->rooms().empty())overworld=state.overworld_exploration->serialize();
    if(overworld.size()>OverworldSurvey::maximum_bytes)throw InvalidSave("OVERWORLD MAP TOO LARGE");
    payload.integer(overworld.size(),2);for(auto byte:overworld)payload.integer(byte,1);
    payload.integer(overworld.size()+4,2);
    if(state.maze_run_selection) {
        const auto begin=payload.bytes.size();
        const auto& selection=*state.maze_run_selection;
        payload.integer(static_cast<unsigned>(selection.difficulty),1);payload.integer(selection.stock+1,1);
        payload.integer(selection.seed,4);
        payload.integer(selection.challenge,1);payload.integer(selection.generation,1);
        const auto selectors=state.generated_maze ? state.generated_maze->scenario()->world().selectors() : std::array<std::uint8_t,6>{};
        for(auto selector:selectors)payload.integer(selector,1);
        const auto& progress=state.maze_run_progress;
        payload.integer(progress.frames,8);payload.integer(progress.entered,1);payload.integer(progress.finished,1);payload.integer(progress.won,1);
        const auto& maze=state.session.scene.maze;payload.integer(bool(maze.scenario_portal),1);
        if(maze.scenario_portal){payload.integer(maze.scenario_portal->room,1);payload.integer(maze.scenario_portal->index,1);}
        payload.integer(maze.scenario_completed,1);payload.integer(payload.bytes.size()-begin+2,2);
    }
    const auto& wide=state.session.scene.room_code_zero_action.wide_spawns;
    if(wide.active()) {
        // V8 appends a fixed-size extension to the unchanged V6/V7 prefix.
        // Its final presence bit disambiguates whether that prefix has a run.
        payload.integer(bool(state.maze_run_selection),1);payload.integer(wide.room,1);
        payload.integer(wide.entered,8);payload.integer(12,2);
    }
    const unsigned prefix_version=wide.active() ? 8 : state.maze_run_selection ? 7 : 6;
    const auto& ground=state.session.scene.sprites.projectiles;
    const bool vehicle=ground.kind!=decomp::ProjectileKind::Ground;
    if(ground.active()) {
        // Keep the entire prior prefix. Bias signed X for a portable negative muzzle.
        payload.integer(prefix_version,1);payload.integer(ground.room,1);payload.integer(ground.camera,2);
        if(vehicle)payload.integer(static_cast<unsigned>(ground.kind),1);
        for(const auto& shot:ground.shots) {
            payload.integer(shot.world_x+65536,4);payload.integer(shot.y,1);
            payload.integer(shot.attributes,1);payload.integer(shot.active,1);
        }
        payload.integer(vehicle ? 35 : 34,2);
    }
    const unsigned projectile_version=ground.active() ? (vehicle ? 10 : 9) : prefix_version;
    const auto& flight=state.session.scene.sprites.flight;
    if(flight.active()) {
        payload.integer(projectile_version,1);payload.integer(flight.room,1);payload.integer(flight.viewport_x,2);
        payload.integer(flight.world_x+65536,4);payload.integer(flight.scripted,1);payload.integer(11,2);
    }
    result.integer(flight.active() ? 11 : projectile_version,4);result.integer(payload.bytes.size(),4);
    result.integer(crc32(payload.bytes.data(),payload.bytes.size()),4);
    for(auto hash:assets)result.integer(hash,8);
    if(result.bytes.size()+payload.bytes.size()>maximum_native_save_bytes)throw InvalidSave("SAVE TOO LARGE");
    result.bytes.insert(result.bytes.end(),payload.bytes.begin(),payload.bytes.end());return result.bytes;
}
bool decode_checkpoint(const std::vector<std::uint8_t>& bytes,const SaveAssetIdentity& assets,
    FrameCheckpoint& output,std::string& error) {
    error.clear();
    try {
        if(bytes.size()<header_bytes || bytes.size()>maximum_native_save_bytes)throw InvalidSave("INVALID SAVE SIZE");
        Reader reader{bytes};for(auto byte:magic)if(reader.integer(1)!=byte)throw InvalidSave("NOT A NATIVE SAVE");
        const auto file_version=reader.integer(4);
        if(file_version<1 || file_version>12)throw InvalidSave("UNSUPPORTED SAVE VERSION");
        if(reader.integer(4)!=bytes.size()-header_bytes)throw InvalidSave("INVALID PAYLOAD SIZE");
        const auto crc=reader.integer(4);
        for(auto hash:assets)if(reader.integer(8)!=hash)throw InvalidSave("DIFFERENT GAME ASSETS");
        if(crc!=crc32(bytes.data()+header_bytes,bytes.size()-header_bytes))throw InvalidSave("SAVE CHECKSUM FAILED");
        if(file_version==12) {
            const auto length=reader.integer(4);
            if(length<header_bytes || length>bytes.size()-reader.at)throw InvalidSave("INVALID CANONICAL SAVE SIZE");
            std::vector<std::uint8_t> inner(bytes.begin()+reader.at,bytes.begin()+reader.at+length);
            reader.at+=length;
            // One bounded envelope only. Nested extension envelopes would add
            // unbounded recursion without adding any continuation information.
            if(inner[8]<1 || inner[8]>11 || inner[9] || inner[10] || inner[11])throw InvalidSave("INVALID CANONICAL SAVE VERSION");
            FrameCheckpoint state;
            if(!decode_checkpoint(inner,assets,state,error))throw InvalidSave(error);
            auto presentation=std::make_shared<AudioPresentationState>();
            presentation->mode=static_cast<golgo::host::AudioRendering>(reader.integer(1));
            const auto audio_bytes=reader.integer(4);
            if(audio_bytes>32768 || audio_bytes!=bytes.size()-reader.at)throw InvalidSave("INVALID AUDIO PRESENTATION SIZE");
            presentation->bytes.assign(bytes.begin()+reader.at,bytes.end());
            if(!presentation->valid())throw InvalidSave("INVALID AUDIO PRESENTATION");
            state.audio_presentation=std::move(presentation);
            output=std::move(state);return true;
        }
        auto simulation_version=file_version;std::size_t simulation_end=bytes.size();
        if(file_version==11) {
            if(bytes.size()<header_bytes+11 || bytes[bytes.size()-2]!=11 || bytes.back()!=0)throw InvalidSave("INVALID FLIGHT EXTENSION SIZE");
            simulation_end-=11;simulation_version=bytes[simulation_end];
            if(simulation_version<6 || simulation_version>10)throw InvalidSave("INVALID FLIGHT PREFIX");
        }
        auto version=simulation_version;std::size_t prefix_end=simulation_end;
        const unsigned projectile_bytes=simulation_version==10 ? 35 : 34;
        if(simulation_version>=9) {
            if(simulation_end<header_bytes+projectile_bytes || bytes[simulation_end-2]!=projectile_bytes || bytes[simulation_end-1]!=0)
                throw InvalidSave("INVALID GROUND PROJECTILE EXTENSION SIZE");
            prefix_end-=projectile_bytes;version=bytes[prefix_end];
            if(version<6 || version>8)throw InvalidSave("INVALID GROUND PROJECTILE PREFIX");
        }
        const bool wide_run=version==8 && prefix_end>=header_bytes+12 && bytes[prefix_end-12]==1;
        if(version==8 && (prefix_end<header_bytes+12 || bytes[prefix_end-12]>1))throw InvalidSave("INVALID WIDE SPAWN EXTENSION");
        FrameCheckpoint state;fields(reader,state);
        if(version>=2)decomp::visit_enemy_damage(state.session.scene,[&](decomp::EnemyDamageState& value){
            value.half_damage=static_cast<std::uint8_t>(reader.integer(1));
            value.expected_health=static_cast<std::uint8_t>(reader.integer(1));
            value.type=static_cast<std::uint8_t>(reader.integer(1));
        });
        if(version>=3)for(auto& history:state.session.scene.audio.pulse_restart_history) {
            reader(history.registers);reader(history.stream);reader(history.remaining);reader(history.active);reader(history.valid);
        }
        if(version>=4) {
            const auto walls_begin=reader.at;
            const auto count=reader.integer(2);
            if(count>decomp::MazeWallHistory::maximum_edges)throw InvalidSave("TOO MANY MAZE WALLS");
            std::vector<decomp::MazeWallEdge> keys;keys.reserve(static_cast<std::size_t>(count));
            for(unsigned i=0;i<count;++i) {
                decomp::MazeWallEdge edge;edge.floor=static_cast<std::uint16_t>(reader.integer(2));
                edge.x=static_cast<std::uint8_t>(reader.integer(1));edge.y=static_cast<std::uint8_t>(reader.integer(1));
                edge.axis=static_cast<std::uint8_t>(reader.integer(1));keys.push_back(edge);
            }
            if(!state.session.scene.maze.destroyed_walls.restore(std::move(keys)))throw InvalidSave("INVALID MAZE WALL HISTORY");
            if(reader.boolean()) {
                decomp::MazeWallPose pose;pose.floor=static_cast<std::uint16_t>(reader.integer(2));
                pose.x=static_cast<std::uint8_t>(reader.integer(1));pose.y=static_cast<std::uint8_t>(reader.integer(1));
                pose.facing=static_cast<std::uint8_t>(reader.integer(1));state.session.scene.maze.painted_breach=pose;
            }
            const auto walls_length=reader.at-walls_begin+2;
            if(reader.integer(2)!=walls_length)throw InvalidSave("INVALID MAZE WALL EXTENSION SIZE");
        }
        if(version>=5) {
            const auto size=reader.integer(2);
            if(size>MazeSurvey::maximum_bytes || size>bytes.size()-reader.at)throw InvalidSave("INVALID MAZE MAP SIZE");
            if(size) {
                auto map=std::make_shared<golgo::host::MazeMap>();
                if(!map->restore(bytes.data()+reader.at,static_cast<std::size_t>(size)) || map->floors().empty())
                    throw InvalidSave("INVALID MAZE EXPLORATION");
                state.maze_exploration=std::move(map);
            }
            reader.at+=static_cast<std::size_t>(size);
            if(reader.integer(2)!=size+4)throw InvalidSave("INVALID MAZE MAP EXTENSION SIZE");
        }
        if(version>=6) {
            const auto size=reader.integer(2);
            if(size>OverworldSurvey::maximum_bytes || size>bytes.size()-reader.at)throw InvalidSave("INVALID OVERWORLD MAP SIZE");
            if(size) {
                auto map=std::make_shared<golgo::host::OverworldMap>();
                if(!map->restore(bytes.data()+reader.at,static_cast<std::size_t>(size)) || map->rooms().empty())
                    throw InvalidSave("INVALID OVERWORLD EXPLORATION");
                state.overworld_exploration=std::move(map);
            }
            reader.at+=static_cast<std::size_t>(size);
            if(reader.integer(2)!=size+4)throw InvalidSave("INVALID OVERWORLD MAP EXTENSION SIZE");
        }
        if(version==7 || wide_run) {
            const auto begin=reader.at;golgo::host::MazeSelection selection;
            selection.difficulty=static_cast<golgo::host::MazeDifficulty>(reader.integer(1));
            const auto entrance=reader.integer(1);if(entrance>18)throw InvalidSave("INVALID STOCK ENTRANCE");
            selection.stock=static_cast<int>(entrance)-1;
            selection.seed=static_cast<std::uint32_t>(reader.integer(4));
            selection.challenge=reader.boolean();selection.generation=static_cast<unsigned>(reader.integer(1));
            std::array<std::uint8_t,6> selectors{};reader(selectors);
            auto canonical=selection;
            if(!canonical_maze_selection(canonical) || canonical.seed!=selection.seed || canonical.generation!=selection.generation)throw InvalidSave("NONCANONICAL MAZE SELECTION");
            state.maze_run_selection=selection;
            if(selection.stock<0) {
                try {state.generated_maze=std::make_shared<const GeneratedMaze>(selection,selectors);}
                catch(const std::invalid_argument& failure){throw InvalidSave(failure.what());}
            } else for(auto selector:selectors)if(selector)throw InvalidSave("STOCK RUN HAS CUSTOM SELECTORS");
            auto& progress=state.maze_run_progress;progress.frames=reader.integer(8);progress.entered=reader.boolean();
            progress.finished=reader.boolean();progress.won=reader.boolean();
            if((!progress.entered && (progress.frames || progress.finished)) || (progress.won && !progress.finished))throw InvalidSave("INVALID MAZE RUN PROGRESS");
            auto& maze=state.session.scene.maze;
            if(reader.boolean()) {
                maze.scenario_portal=decomp::MazeScenarioPortalKey{static_cast<std::uint8_t>(reader.integer(1)),static_cast<std::uint8_t>(reader.integer(1))};
                if(!state.generated_maze || !state.generated_maze->scenario()->portal(*maze.scenario_portal))throw InvalidSave("INVALID PENDING MAZE PORTAL");
            }
            maze.scenario_completed=reader.boolean();
            const auto expected_length=reader.at-begin+2;
            if(reader.integer(2)!=expected_length)throw InvalidSave("INVALID SCENARIO EXTENSION SIZE");
        }
        if(version>=8) {
            if(reader.boolean()!=wide_run)throw InvalidSave("INVALID WIDE RUN FLAG");
            auto& wide=state.session.scene.room_code_zero_action.wide_spawns;
            wide.room=static_cast<std::uint8_t>(reader.integer(1));wide.entered=reader.integer(8);
            if(reader.integer(2)!=12 || !wide.active() || !wide.valid())throw InvalidSave("INVALID WIDE SPAWN PROGRESS");
        }
        if(reader.at!=prefix_end)throw InvalidSave("TRAILING SAVE PREFIX DATA");
        if(simulation_version>=9) {
            if(reader.integer(1)!=version)throw InvalidSave("INVALID GROUND PROJECTILE PREFIX");
            auto& ground=state.session.scene.sprites.projectiles;
            ground.room=static_cast<std::uint8_t>(reader.integer(1));ground.camera=static_cast<std::uint16_t>(reader.integer(2));
            if(simulation_version==10) {
                const auto kind=reader.integer(1);
                if(kind<1 || kind>2)throw InvalidSave("INVALID VEHICLE PROJECTILE KIND");
                ground.kind=static_cast<decomp::ProjectileKind>(kind);
            }
            for(auto& shot:ground.shots) {
                const auto x=reader.integer(4);if(x>196607)throw InvalidSave("INVALID GROUND PROJECTILE X");
                shot.world_x=static_cast<std::int32_t>(x)-65536;shot.y=static_cast<std::uint8_t>(reader.integer(1));
                shot.attributes=static_cast<std::uint8_t>(reader.integer(1));shot.active=reader.boolean();
            }
            if(reader.integer(2)!=projectile_bytes || !ground.active() || !ground.valid())throw InvalidSave("INVALID GROUND PROJECTILE STATE");
        }
        if(reader.at!=simulation_end)throw InvalidSave("TRAILING SIMULATION DATA");
        if(file_version==11) {
            if(reader.integer(1)!=simulation_version)throw InvalidSave("INVALID FLIGHT PREFIX");
            auto& flight=state.session.scene.sprites.flight;
            flight.room=static_cast<std::uint8_t>(reader.integer(1));flight.viewport_x=static_cast<std::uint16_t>(reader.integer(2));
            const auto x=reader.integer(4);if(x>196607)throw InvalidSave("INVALID FLIGHT WORLD X");
            flight.world_x=static_cast<std::int32_t>(x)-65536;flight.scripted=reader.boolean();
            if(reader.integer(2)!=11 || !flight.active() || !flight.valid())throw InvalidSave("INVALID FLIGHT STATE");
        }
        if(reader.at!=bytes.size())throw InvalidSave("TRAILING SAVE DATA");
        if(!valid_state(state))throw InvalidSave("INVALID NATIVE STATE");
        output=std::move(state);return true;
    }catch(const InvalidSave& e){error=e.what();return false;}
}
} // namespace golgo13::native
