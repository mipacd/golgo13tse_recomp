#pragma once
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace golgo13::decomp {
// Fixed storage, no allocation or compiler intrinsics. A second bitmap skips
// empty 32-byte groups when retained RAM is sparse. Traversal remains ascending
// so game-bus write order and the canonical save encoding do not change.
template<std::size_t Count> class RetainedByteIndices {
    static_assert(Count>0 && Count<=2048,"Retained RAM index exceeds its bounded domain");
    static constexpr unsigned words=(Count+31)/32,groups=(words+31)/32;
public:
    void insert(unsigned index) noexcept {
        assert(index<Count);
        const auto word=index/32;
        written_[word]|=std::uint32_t{1}<<(index%32);
        occupied_[word/32]|=std::uint32_t{1}<<(word%32);
    }
    bool contains(unsigned index) const noexcept {
        assert(index<Count);
        return (written_[index/32]&(std::uint32_t{1}<<(index%32)))!=0;
    }
    template<class Visitor> void for_each(Visitor&& visitor) const {
        for(unsigned group=0;group<groups;++group) {
            auto occupied=occupied_[group];unsigned word=group*32;
            while(occupied) {
                if(occupied&1u) {
                    auto written=written_[word];unsigned index=word*32;
                    while(written) {
                        if(written&1u)visitor(index);
                        written>>=1;++index;
                    }
                }
                occupied>>=1;++word;
            }
        }
    }
    bool operator==(const RetainedByteIndices& other) const noexcept {return written_==other.written_;}
    bool operator!=(const RetainedByteIndices& other) const noexcept {return !(*this==other);}
private:
    std::array<std::uint32_t,words> written_{};
    std::array<std::uint32_t,groups> occupied_{}; // Derived; never serialized.
};
} // namespace golgo13::decomp
