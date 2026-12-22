#include "frame_runtime.hpp"
#include "stage_select.hpp"
#include <stdexcept>

namespace golgo13::native {
bool FrameRuntime::start_act(unsigned index,std::string& error) {
    error.clear();
    if(updating_){error="NATIVE UPDATE IN PROGRESS";return false;}
    if(index>=golgo::host::acts.size()){error="INVALID ACT";return false;}
    const auto& act=golgo::host::acts[index];
    // Validate the actual title event, not the shorter hidden checkpoint list.
    const unsigned family=act.opening_room<0x12 ? 0 : act.opening_room<0x30 ? 1 : act.opening_room<0x40 ? 2 : 3;
    bool found=false;
    if (const auto* list = assets_->scene_effects().events(decomp::SceneEffectFamily::Primary, static_cast<std::uint8_t>(family)))
        for (const auto& event : list->entries)
            if (event.room == act.opening_room && event.effect() == index + 1 && event.scroll() == act.packed_scroll >> 4) {
                found = true; break;
            }
    if(!found){error="UNSUPPORTED ACT TITLE TABLE";return false;}
    try {
        // The candidate owns its own bus/devices. Failure leaves the live game
        // intact. No pending request, CPU jump, instruction callback or synthetic
        // stack frame is exposed between reset and completed initialization.
        auto next=std::make_unique<FrameRuntime>(assets_);
        next->configure_actor_viewport(actor_viewport_aspect());
        next->configure_gameplay_rules(bus_.configured_gameplay_rules());
        next->configure_maze_turn_audio(maze_turn_audio_);
        next->configure_remember_maze_walls(remember_maze_walls_);
        next->configure_audio(devices_.audio().state().sample_rate);next->reset();
        decomp::ActStartRequest request{act.opening_room,act.packed_scroll,act.sound_variant,act.spawn};
        if(act.restore_maze_plan)request.maze_resume=decomp::MazeStoryContext{
            decomp::MazeRoomManager::story_resume_plan(),assets_->maze_visuals().upload_stub(),3};
        if(!next->session_.prepare_act_choice(next->bus_,act.opening_room) ||
           next->update(0).status!=decomp::NativeStepStatus::Advanced ||
           !next->session_.finish_act_choice(next->bus_,request,&assets_->maze_world()) ||
           next->update(0).status!=decomp::NativeStepStatus::Advanced)
            throw std::runtime_error("ACT INITIALIZATION UNSUPPORTED");
        const auto state=next->checkpoint();
        if(!state || !restore(*state))throw std::runtime_error("ACT STATE REJECTED");
        return true;
    }catch(const std::exception& failure){error=failure.what();return false;}
}
} // namespace golgo13::native
