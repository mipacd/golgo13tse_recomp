#include "frame_runtime.hpp"
#include <stdexcept>

namespace golgo13::native {
bool FrameRuntime::start_maze_run(golgo::host::MazeSelection selection,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    if(!canonical_maze_selection(selection)){error="INVALID MAZE RUN";return false;}
    if(selection.stock<0)return start_generated_maze(selection,error);
    try {
        auto next=std::make_unique<FrameRuntime>(assets_);
        next->configure_gameplay_rules(bus_.configured_gameplay_rules());
        next->configure_maze_turn_audio(maze_turn_audio_);next->configure_remember_maze_walls(remember_maze_walls_);
        next->configure_audio(devices_.audio().state().sample_rate);
        if(!next->start_maze_room(static_cast<unsigned>(selection.stock),error))return false;
        next->maze_run_selection_=selection;next->maze_run_progress_={};next->maze_run_progress_.entered=true;
        next->bus_.set_maze_run_challenge(selection.challenge);
        const auto state=next->checkpoint();
        if(!state || !restore(*state))throw std::runtime_error("STOCK MAZE RUN STATE REJECTED");
        return true;
    }catch(const std::exception& failure){error=failure.what();return false;}
}
bool FrameRuntime::start_generated_maze(golgo::host::MazeSelection selection,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    try {
        auto data=std::make_shared<const GeneratedMaze>(selection,assets_->maze_world());
        auto next=std::make_unique<FrameRuntime>(assets_);
        next->configure_gameplay_rules(bus_.configured_gameplay_rules());
        next->configure_maze_turn_audio(maze_turn_audio_);
        next->configure_remember_maze_walls(remember_maze_walls_);
        next->configure_audio(devices_.audio().state().sample_rate);next->reset();
        next->generated_=data;next->maze_run_selection_=data->definition().selection;
        next->bus_.set_maze_run_challenge(selection.challenge);next->bus_.set_maze_scenario(data->scenario());
        next->survey_=MazeSurvey(std::make_shared<const MazeLayoutCatalog>(data->scenario()->world_data()));
        if(!next->session_.prepare_maze_entry(next->bus_,0))throw std::runtime_error("GENERATED MAZE ENTRY REJECTED");
        for(unsigned tick=0;tick<256;++tick) {
            if(next->update(0).status!=decomp::NativeStepStatus::Advanced)throw std::runtime_error("GENERATED MAZE INITIALIZATION UNSUPPORTED");
            const auto& scene=next->session_.scene();
            if(scene.opening().state().prg_bank_shadow==4 && scene.phase()==decomp::GameplayPhase::BankFourHandoff && scene.maze().state().frame_state==8) {
                const auto state=next->checkpoint();
                if(!state || !restore(*state))throw std::runtime_error("GENERATED MAZE STATE REJECTED");
                return true;
            }
        }
        throw std::runtime_error("GENERATED MAZE DID NOT REACH INPUT");
    }catch(const std::exception& failure){error=failure.what();return false;}
}
bool FrameRuntime::start_maze_room(unsigned selector,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    if(selector>=18 || !assets_->maze_world().layout(selector)){error="INVALID MAZE ROOM";return false;}
    try {
        auto next=std::make_unique<FrameRuntime>(assets_);
        next->configure_gameplay_rules(bus_.configured_gameplay_rules());
        next->configure_maze_turn_audio(maze_turn_audio_);
        next->configure_remember_maze_walls(remember_maze_walls_);
        next->configure_audio(devices_.audio().state().sample_rate);next->reset();
        if(!next->session_.prepare_maze_entry(next->bus_,static_cast<std::uint8_t>(selector)))
            throw std::runtime_error("MAZE ENTRY REJECTED");
        for(unsigned tick=0;tick<256;++tick) {
            if(next->update(0).status!=decomp::NativeStepStatus::Advanced)
                throw std::runtime_error("MAZE INITIALIZATION UNSUPPORTED");
            const auto& scene=next->session_.scene();
            if(scene.opening().state().prg_bank_shadow==4 && scene.phase()==decomp::GameplayPhase::BankFourHandoff &&
               scene.maze().state().frame_state==8) {
                const auto state=next->checkpoint();
                if(!state || !restore(*state))throw std::runtime_error("MAZE ENTRY STATE REJECTED");
                return true;
            }
        }
        throw std::runtime_error("MAZE ENTRY DID NOT REACH INPUT");
    }catch(const std::exception& failure){error=failure.what();return false;}
}
}
