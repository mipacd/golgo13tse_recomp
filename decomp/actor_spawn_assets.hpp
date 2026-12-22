#pragma once
#include "bank_six_spawn_handler.hpp"
#include <array>
#include <vector>
namespace golgo13::decomp {
class ActorSpawnAssets {
public:
    struct Entry {
        std::uint8_t selector=0, coordinate=0, auxiliary=0, marker=0, offset=0;
        std::uint16_t handler=0;
        unsigned world_x() const noexcept {return unsigned(coordinate)*16;}
    };
    struct List {std::uint16_t compatibility_address=0;std::vector<Entry> entries;bool valid=false;};
    explicit ActorSpawnAssets(const std::vector<std::uint8_t>& program);
    const List* room(unsigned index) const noexcept {return index<rooms_.size() && rooms_[index].valid ? &rooms_[index] : nullptr;}
    static bool eligible(BankSixSpawnHandler handler,std::uint8_t frame) noexcept {
        if(handler==BankSixSpawnHandler::TypeCE || handler==BankSixSpawnHandler::TypeD6)return (frame&1)==0;
        if(handler==BankSixSpawnHandler::Type51Group)return (frame&1)!=0;
        return true;
    }
private:
    std::array<List,79> rooms_{};
};
// One bit per original four-byte entry. This is owned gameplay progress,
// separate from raw spawn cursors and from the host's viewport preference.
struct WideSpawnProgress {
    std::uint8_t room=255;
    std::uint64_t entered=0;
    bool valid() const noexcept {return room==255 ? entered==0 : room<79 && !(entered>>63);}
    bool active() const noexcept {return room!=255;}
    bool contains(unsigned index) const noexcept {return index<63 && (entered&(std::uint64_t{1}<<index));}
    void set(unsigned index,bool value=true) noexcept {
        if(index>=63)return;
        const auto bit=std::uint64_t{1}<<index;if(value)entered|=bit;else entered&=~bit;
    }
};
inline bool valid_wide_spawn_progress(const WideSpawnProgress& progress,const ActorSpawnAssets& assets) noexcept {
    if(!progress.valid())return false;
    if(!progress.active())return true;
    const auto* list=assets.room(progress.room);
    return list && !(progress.entered>>list->entries.size());
}
} // namespace golgo13::decomp
