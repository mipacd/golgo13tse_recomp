#include "frame_runtime.hpp"
#include "test_route_input.hpp"
#include "display_palette.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
std::vector<std::uint8_t> load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "Missing campaign assets: " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void image(const std::filesystem::path& path, const FrameRuntime& game) {
    std::ofstream file(path, std::ios::binary);
    file << "P6\n256 240\n255\n";
    for (const auto index : game.display().pixels()) {
        const auto color = display_palette[index & 511];
        const char rgb[]{char(color >> 16), char(color >> 8), char(color)};
        file.write(rgb, 3);
    }
    require(bool(file), "Cannot write campaign capture");
}
struct Route {
    unsigned act;
    std::vector<unsigned> encounters;
    unsigned destination, phase, bank, limit;
    bool precise = false;
    unsigned ending_frame = 0;
};
void run(const std::shared_ptr<const NativeCartridgeImage>& assets,
         const std::filesystem::path& output, const Route& route) {
    auto game = std::make_unique<FrameRuntime>(assets);
    auto replay = std::make_unique<FrameRuntime>(assets);
    GameplayRules rules;
    // Navigation coverage: these protections do not skip encounters, damage
    // reactions, scripts, target HP, return delays or room-loading routines.
    rules.health = CounterProtection::Infinite;
    rules.ammunition = CounterProtection::Infinite;
    rules.disable_passive_health_loss = true;
    // Cheats are host preferences, intentionally excluded from game saves.
    // Both hosts must use the same policy for a continuation comparison.
    require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),
            "Cannot set navigation protections");
    game->reset();
    std::string error;
    require(game->start_act(route.act - 1, error), "Cannot start campaign act: " + error);
    unsigned entered = 0, returned = 0, replayed = 0;
    unsigned boss_variants = 0;
    std::array<bool, 128> ending_frames{};
    test::PanZoomAimMemory aim_memory;
    bool active = false, cleared = false, saved = false, reached = false;
    for (unsigned tick = 0; tick < route.limit; ++tick) {
        const auto& before = game->session().scene();
        const auto bank = before.opening().state().prg_bank_shadow;
        const auto& pan = before.pan_zoom().state();
        if (bank == 2 && pan.phase == 19 && !active) {
            require(entered < route.encounters.size() && pan.room == route.encounters[entered],
                    "Unexpected connected pan/zoom encounter in Act " + std::to_string(route.act));
            require(pan.object_count != 0 && pan.failure_status == 0, "Invalid encounter entry");
            active = true; cleared = false; ++entered;
            image(output / ("act-" + std::to_string(route.act) + "-pan-" + std::to_string(entered) + ".ppm"), *game);
            std::vector<std::uint8_t> bytes;
            require(game->export_save(bytes, error) && replay->import_save(bytes, error), "Cannot save encounter entry");
            std::ofstream file(output / ("act-" + std::to_string(route.act) + "-pan-" + std::to_string(entered) + ".g13s"), std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            require(bool(file), "Cannot retain campaign save");
            saved = true;
        }
        if (active && bank == 2) {
            require(pan.failure_status == 0, "Encounter took a failure return");
            cleared |= pan.object_count == 0;
            if (pan.room == 0x69) boss_variants |= 1u << (pan.special_variant & 7);
        }
        const auto input = test::campaign_input(before, tick, true, route.precise, route.precise ? &aim_memory : nullptr);
        const auto result = game->update(input);
        require(result.status == NativeStepStatus::Advanced,
                "Campaign stopped in Act " + std::to_string(route.act) + " update " + std::to_string(tick));
        if (saved) {
            const auto replay_result = replay->update(input);
            if (replay_result.status != NativeStepStatus::Advanced ||
                game->memory().cpu_ram != replay->memory().cpu_ram ||
                game->display().pixels() != replay->display().pixels() ||
                game->display().pcm() != replay->display().pcm()) {
                image(output / "live-mismatch.ppm", *game); image(output / "replay-mismatch.ppm", *replay);
                for(unsigned at=0;at<game->memory().cpu_ram.size();++at)
                    if(game->memory().cpu_ram[at]!=replay->memory().cpu_ram[at])
                        std::cerr<<"RAM "<<std::hex<<at<<": "<<unsigned(game->memory().cpu_ram[at])<<" / "<<unsigned(replay->memory().cpu_ram[at])<<std::dec<<'\n';
                throw std::runtime_error("Campaign save replay diverged: act=" + std::to_string(route.act) +
                    " tick=" + std::to_string(tick) + " status=" + std::to_string(unsigned(replay_result.status)) +
                    " ram=" + std::to_string(game->memory().cpu_ram == replay->memory().cpu_ram) +
                    " pixels=" + std::to_string(game->display().pixels() == replay->display().pixels()) +
                    " pcm=" + std::to_string(game->display().pcm() == replay->display().pcm()));
            }
            ++replayed;
        }
        const auto& after = game->session().scene();
        const auto after_bank = after.opening().state().prg_bank_shadow;
        if (after_bank == 5 && after.opening().state().frame_index < ending_frames.size())
            ending_frames[after.opening().state().frame_index] = true;
        if (active && after_bank != 2) {
            require(after_bank == 0 && cleared, "Encounter did not clear before returning");
            const auto encounter = route.encounters[returned];
            // Independent asset check of the original return-room triplet.
            const unsigned offset = 2 * 16384 + 0x1c3 + 3 * (encounter - 0x50);
            const auto& prg = assets->program_data();
            const auto& room = after.rooms().state();
            require(room.pending_room == prg[offset] && room.packed_initial_scroll == prg[offset + 1] &&
                    room.spawn_coordinate == prg[offset + 2], "Pan/zoom return disagrees with cartridge route");
            active = false; ++returned;
            std::cout << "Act " << route.act << " encounter " << encounter << " cleared at update " << tick + 1 << '\n';
        }
        if (returned == route.encounters.size() && after_bank == route.bank &&
            (route.destination == 256 || after.rooms().state().active_room == route.destination) &&
            static_cast<unsigned>(after.phase()) == route.phase &&
            (!route.ending_frame || after.opening().state().frame_index == route.ending_frame) &&
            (route.bank != 4 || after.maze().state().frame_state == 8)) {
            image(output / ("act-" + std::to_string(route.act) + "-destination.ppm"), *game);
            reached = true;
            break;
        }
    }
    require(reached && entered == returned && replayed != 0, "Connected campaign destination not reached");
    if (route.ending_frame) {
        require((boss_variants & 0x7e) == 0x7e, "Final encounter skipped a boss variant");
        for (const unsigned state : {0x48, 0x49, 0x4a, 0x52, 0x54, 0x5b, 0x5e})
            require(ending_frames[state], "Ending tableau path was not completed");
    }
    std::vector<std::uint8_t> a, b;
    require(game->export_save(a, error) && replay->export_save(b, error) && a == b,
            "Campaign destination continuation differs");
    std::cout << "Act " << route.act << ": " << returned << " cleared encounters, " << replayed
              << " exact RAM/pixel/PCM replay updates; destination verified\n";
}
}
int main(int argc, char** argv) { try {
    require(argc == 3, "Expected assets and campaign output directory");
    const std::filesystem::path assets = argv[1], output = argv[2];
    std::filesystem::create_directories(output);
    const auto image = std::make_shared<const NativeCartridgeImage>(load(assets / "prg.bin"), load(assets / "chr.bin"));
    for (const Route& route : std::vector<Route>{
        {2, {0x51}, 0x09, 4, 0, 10000},
        {3, {0x60}, 0x0a, 5, 0, 6000},
        {4, {0x5d}, 0x14, 3, 0, 14000},
        {7, {0x53}, 0x32, 32, 4, 18000},
        {9, {0x57, 0x58}, 0x4d, 3, 0, 17000},
        {10, {0x54}, 0x41, 3, 0, 11000},
        {13, {0x69}, 256, 12, 5, 36000, true, 0x5e}}) run(image, output, route);
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } }
