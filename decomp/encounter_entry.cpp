#include "encounter_manager.hpp"

namespace golgo13::decomp {
namespace {

// A transient view of a bank-six actor. X wraps as a byte in $D26B, but
// absolute indexed field addresses can carry into page four. Read OAM
// metadata only after the encounter prologue's shared page-four stores.
class EncounterCandidate {
public:
    explicit EncounterCandidate(std::uint8_t offset) : address_(0x310+offset) {}
    std::uint8_t marker(BootBus& bus) const { return bus.read(address_+7); }
    std::uint8_t y(BootBus& bus) const { return bus.read(address_+1); }
    std::uint8_t x(BootBus& bus) const { return bus.read(address_+2); }
    std::uint8_t oam_begin(BootBus& bus) const { return bus.read(address_+3); }
    std::uint8_t sprite_count(BootBus& bus) const { return bus.read(address_+4); }
private:
    std::uint16_t address_;
};

struct EncounterOamReservation {
    static constexpr std::uint8_t front_begin=0x58;
    std::uint8_t actor_bytes=0;
    std::uint8_t after_actor=0;

    void prepare(BootBus& bus, const EncounterCandidate& actor) {
        actor_bytes=static_cast<std::uint8_t>(actor.sprite_count(bus)<<2);
        bus.write(4,actor_bytes); // $D2DB precedes the OAM-base lookup/ADC.
        after_actor=static_cast<std::uint8_t>(actor.oam_begin(bus)+actor_bytes);
        bus.write(4,after_actor);
    }
    void blank_surroundings(BootBus& bus, const EncounterCandidate& actor) const {
        // $D308/$D318 clear BYTE spans, not just sprite Y components.
        // Both are do/while loops; a nominally empty span still writes once.
        auto before=front_begin;
        do {
            bus.write(static_cast<std::uint16_t>(0x200+before),0xF0);
            ++before; bus.write(2,before);
        } while (before<actor.oam_begin(bus));
        auto after=after_actor;
        do {
            bus.write(static_cast<std::uint16_t>(0x200+after),0xF0);
            ++after; bus.write(4,after);
        } while (after<0xE0);
    }
};

bool outside_margin(std::uint8_t delta, std::uint8_t positive, std::uint8_t negative) {
    return delta>=positive && delta<negative;
}
}

bool EncounterManager::try_start_phase_three(BootBus& bus, std::uint8_t phase) {
    return advance_phase_three_entry(bus,phase,0).started;
}

EncounterEntryResult EncounterManager::advance_phase_three_entry(
    BootBus& bus, std::uint8_t phase, std::uint8_t incoming_cpu_x) {
    // $D255-$D307: the first marked actor decides this call, even if its
    // proximity test fails and a later marked actor would have matched.
    EncounterEntryResult result{false,incoming_cpu_x};
    if (phase!=3 || state_.character_setup_state!=0 || state_.encounter_pending!=0)
        return result;
    if (state_.active_object_count!=0) result.cpu_x=0;
    for (unsigned visit=0;visit<state_.active_object_count;++visit) {
        const EncounterCandidate actor(result.cpu_x);
        const auto marker=actor.marker(bus);
        if (marker<0x80) {
            result.cpu_x=static_cast<std::uint8_t>(result.cpu_x+0x10);
            continue;
        }
        state_.encounter_id=static_cast<std::uint8_t>(marker-0x80);
        bus.write(0x400,state_.encounter_id);
        const auto actor_y=actor.y(bus); bus.write(0,actor_y);
        const auto actor_x=actor.x(bus); bus.write(1,actor_x);
        const auto dy=static_cast<std::uint8_t>(bus.read(0x238)-actor_y);
        if (outside_margin(dy,0x10,0xF0)) return result;
        const auto dx=static_cast<std::uint8_t>(bus.read(0x23B)-actor_x);
        if (outside_margin(dx,0x16,0xEA)) return result;

        state_.frame_stage=0; bus.write(0x410,0);
        state_.return_prg_bank=0; bus.write(0x403,0);
        bus.write(0x5D,2); bus.write(3,2); bus.write(5,2);
        state_.route=BankThreeRoute::Encounter; bus.write(0x402,2);
        bus.write(2,EncounterOamReservation::front_begin);
        EncounterOamReservation reservation;
        reservation.prepare(bus,actor);
        bus.write(0x5C,reservation.after_actor);
        auto object_begin=reservation.after_actor;
        if (static_cast<std::uint8_t>(actor.oam_begin(bus)-reservation.front_begin)>=0x30) {
            object_begin=reservation.front_begin; bus.write(0x5C,object_begin);
        }
        state_.object_address=static_cast<std::uint16_t>(0x200|object_begin);
        reservation.blank_surroundings(bus,actor);
        bus.write(0x110,0);
        state_.encounter_pending=1; bus.write(0x113,1);
        state_.prg_bank_shadow=3; bus.write(0xFB,3);
        // Blanking can touch this owner's retained scene sprites and an
        // older bound object. Reconcile those views before taking a snapshot.
        import_legacy_state(bus);
        result.started=true;
        return result;
    }
    return result;
}

} // namespace golgo13::decomp
