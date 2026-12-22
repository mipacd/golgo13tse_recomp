#include "maze_view.hpp"

namespace golgo13::decomp {
std::optional<MazeViewSample> MazeViewSampler::sample(std::uint8_t width,MazePose pose,
    const std::array<std::uint8_t,256>& window,
    const std::array<std::uint8_t,6>& selectors) noexcept {
    if(!width || width>16 || static_cast<unsigned>(pose.facing)>3)return std::nullopt;
    MazeViewSample result;
    auto& view=result.view;
    unsigned orientation=0;
    const auto negative_width=static_cast<std::uint8_t>(-width);
    switch(pose.facing) {
    case MazeFacing::North:view.forward_step=negative_width;view.side_step=255;orientation=3;break;
    case MazeFacing::East:view.forward_step=1;view.side_step=negative_width;orientation=0;break;
    case MazeFacing::South:view.forward_step=width;view.side_step=1;orientation=1;break;
    case MazeFacing::West:view.forward_step=255;view.side_step=width;orientation=2;break;
    }
    for(unsigned i=0;i<3;++i)view.field_selectors[i]=selectors[orientation+i];
    const auto base=static_cast<std::uint8_t>(pose.y*width+pose.x);
    const std::array<std::uint8_t,3> starts{base,
        static_cast<std::uint8_t>(base+view.side_step),static_cast<std::uint8_t>(base-view.side_step)};
    for(unsigned lane=0;lane<3;++lane) {
        auto offset=starts[lane];
        for(unsigned depth=0;depth<4;++depth) {
            const auto index=lane*4+depth;
            result.offsets[index]=offset;view.cell_bytes[index]=window[offset];
            offset=static_cast<std::uint8_t>(offset+view.forward_step);
        }
    }
    const auto field=[](std::uint8_t cell,std::uint8_t selector) {
        const unsigned shifts=selector<3 ? 2*selector : 6;
        return static_cast<std::uint8_t>((cell>>shifts)&3);
    };
    for(unsigned depth=0;depth<4;++depth)for(unsigned group=0;group<3;++group)
        view.near_fields[group*4+depth]=field(view.cell_bytes[depth],view.field_selectors[group==0 ? 1 : group==1 ? 0 : 2]);
    for(unsigned i=0;i<8;++i)view.far_fields[i]=field(view.cell_bytes[i+4],view.field_selectors[1]);
    return result;
}
}
