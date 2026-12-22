#pragma once
// Developer-only GPU corpus: annotated storage plus connected native saves.
#include "capture_fixture.hpp"
namespace golgo13::native::test {
inline std::vector<CapturedScene> sidescroll_checkpoints(const std::string& fixture,
    const std::string& dialogue_directory,std::shared_ptr<const decomp::NativeCartridgeImage> image) {
    auto captures=captured_checkpoints(fixture,image);
    for(const char* name:{"native-dialogue-conversation.g13s","native-dialogue-sign.g13s"}) {
        std::ifstream file(dialogue_directory+"/"+name,std::ios::binary);
        if(!file)throw std::runtime_error("Missing connected native dialogue fixture");
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
        auto game=std::make_unique<FrameRuntime>(image);std::string error;
        if(!game->import_save(bytes,error))throw std::runtime_error("Invalid connected dialogue fixture: "+error);
        const auto checkpoint=game->checkpoint();
        if(!checkpoint)throw std::runtime_error("Incomplete connected dialogue fixture");
        captures.push_back({name,*checkpoint});
    }
    return captures;
}
}
