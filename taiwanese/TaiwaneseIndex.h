#ifndef POKERCFR_TAIWANESEINDEX_H
#define POKERCFR_TAIWANESEINDEX_H
#include <bit>
#include <limits>
#include <vector>
#include "Taiwanese.h"

namespace TAIWANESE {
using SuitMasks=std::array<uint16_t,4>;

// A hand modulo suit permutations is the sorted multiset of its four 13-bit suit masks.
// DP counts multisets of `slots` masks >= `lower` with `cards` set bits in total.
class HandIndexer {
public:
  static constexpr uint32_t HANDS=6009159;
  static constexpr uint64_t PHYSICAL_HANDS=133784560;
  static const HandIndexer & instance(){static const HandIndexer indexer;return indexer;}
  uint32_t size() const{return count(0,4,7);}
  uint32_t rank(const SuitMasks & masks) const{
    validate_masks(masks);uint32_t index=0;int lower=0,remaining=7,slots=4;
    for(auto mask:masks){
      index+=count(lower,slots,remaining)-count(mask,slots,remaining);
      lower=mask;remaining-=std::popcount(mask);--slots;
    }
    return index;
  }
  SuitMasks unrank(uint32_t index) const{
    if(index>=size())throw std::out_of_range("Taiwanese hand index");
    SuitMasks masks{};int lower=0,remaining=7,slots=4;
    for(auto & mask:masks){
      const auto base=count(lower,slots,remaining);int lo=lower,hi=8191;
      while(lo<hi){const int mid=(lo+hi)/2;if(index<base-count(mid+1,slots,remaining))hi=mid;else lo=mid+1;}
      mask=uint16_t(lo);index-=base-count(lo,slots,remaining);
      remaining-=std::popcount(mask);lower=lo;--slots;
    }
    if(index||remaining)throw std::logic_error("Invalid hand-index DP");
    return masks;
  }
  static unsigned orbit_size(const SuitMasks & masks){
    validate_masks(masks);unsigned stabiliser=1;
    for(int i=0;i<4;){int j=i+1;while(j<4&&masks[j]==masks[i])++j;for(int k=2;k<=j-i;k++)stabiliser*=unsigned(k);i=j;}
    return 24/stabiliser;
  }
  static Hand hand(const SuitMasks & masks){
    validate_masks(masks);Hand out;int i=0;
    for(int suit=0;suit<4;suit++)for(int rank=0;rank<13;rank++)if(masks[suit]&(1u<<rank))out[i++]=Card(rank,suit);
    return out;
  }
  static uint32_t burnside_count(){
    std::array<int,4> permutation{0,1,2,3};uint64_t total=0;
    do{
      std::array<bool,4> seen{};std::vector<int> lengths;
      for(int s=0;s<4;s++)if(!seen[s]){int n=0,t=s;do{seen[t]=true;++n;t=permutation[t];}while(!seen[t]);lengths.push_back(n);}
      std::array<uint64_t,8> dp{};dp[0]=1;
      for(int rank=0;rank<13;rank++)for(int length:lengths)for(int k=7;k>=length;k--)dp[k]+=dp[k-length];
      total+=dp[7];
    }while(std::next_permutation(permutation.begin(),permutation.end()));
    if(total%24)throw std::logic_error("Nonintegral Burnside count");
    return uint32_t(total/24);
  }
private:
  std::vector<uint32_t> counts_;
  static size_t offset(int lower,int slots,int cards){return (size_t(lower)*5+size_t(slots))*8+size_t(cards);}
  uint32_t count(int lower,int slots,int cards) const{return counts_[offset(lower,slots,cards)];}
  static void validate_masks(const SuitMasks & masks){
    int cards=0;
    for(int i=0;i<4;i++){if(masks[i]>=8192||(i&&masks[i]<masks[i-1]))throw std::invalid_argument("Unsorted or invalid suit masks");cards+=std::popcount(masks[i]);}
    if(cards!=7)throw std::invalid_argument("Expected seven distinct natural cards");
  }
  HandIndexer():counts_(8193*5*8){
    for(int lower=0;lower<=8192;lower++)counts_[offset(lower,0,0)]=1;
    for(int lower=8191;lower>=0;lower--){
      const int bits=std::popcount(unsigned(lower));
      for(int slots=1;slots<=4;slots++)for(int cards=0;cards<=7;cards++){
        uint64_t n=count(lower+1,slots,cards);
        if(bits<=cards)n+=count(lower,slots-1,cards-bits);
        if(n>std::numeric_limits<uint32_t>::max())throw std::overflow_error("Hand index count");
        counts_[offset(lower,slots,cards)]=uint32_t(n);
      }
    }
    if(size()!=HANDS)throw std::logic_error("Unexpected canonical hand count");
  }
};

inline int action_id(int top,int middle_mask){
  static const auto table=[] {
    std::array<std::array<int,128>,7> ids{};for(auto & row:ids)row.fill(-1);
    for(int a=0;a<ACTIONS;a++){const auto & x=actions()[a];ids[x.top][(1<<x.middle[0])|(1<<x.middle[1])]=a;}return ids;
  }();
  if(top<0||top>=7||middle_mask<0||middle_mask>=128||table[top][middle_mask]<0)throw std::invalid_argument("Invalid mapped set");
  return table[top][middle_mask];
}
inline int mapped_action(int action,const std::array<uint8_t,7> & positions){
  const auto & x=actions().at(size_t(action));
  return action_id(positions[x.top],(1<<positions[x.middle[0]])|(1<<positions[x.middle[1]]));
}
struct CanonicalHand {
  SuitMasks masks{};
  uint32_t index=0;
  unsigned orbit=0;
  std::array<uint8_t,7> input_to_canonical{},canonical_to_input{};
  std::array<uint8_t,4> suit_to_canonical{};
  int canonical_action(int input_action) const{return mapped_action(input_action,input_to_canonical);}
  int input_action(int canonical_action) const{return mapped_action(canonical_action,canonical_to_input);}

  // Adjacent equal nonempty suit masks generate the full stabiliser. Empty-suit swaps act trivially.
  std::array<int,ACTIONS> action_orbits() const{
    std::array<int,ACTIONS> representative{};std::iota(representative.begin(),representative.end(),0);
    auto root=[&](int a){while(representative[a]!=a){representative[a]=representative[representative[a]];a=representative[a];}return a;};
    const auto cards=HandIndexer::hand(masks);
    std::array<std::array<int,13>,4> position{};for(auto & row:position)row.fill(-1);
    for(int i=0;i<7;i++)position[cards[i].get_suit()][cards[i].get_rank()]=i;
    for(int s=0;s<3;s++)if(masks[s]&&masks[s]==masks[s+1]){
      std::array<uint8_t,7> permutation{};
      for(int i=0;i<7;i++){const int suit=cards[i].get_suit(),other=suit==s?s+1:suit==s+1?s:suit;permutation[i]=uint8_t(position[other][cards[i].get_rank()]);}
      for(int a=0;a<ACTIONS;a++){int x=root(a),y=root(mapped_action(a,permutation));if(x!=y)representative[std::max(x,y)]=std::min(x,y);}
    }
    for(auto & a:representative)a=root(a);
    return representative;
  }
  std::array<double,ACTIONS> project_suit_invariant(const std::array<double,ACTIONS> & values) const{
    const auto orbits=action_orbits();std::array<double,ACTIONS> sums{},out{};std::array<int,ACTIONS> counts{};
    for(int a=0;a<ACTIONS;a++){sums[orbits[a]]+=values[a];++counts[orbits[a]];}
    for(int a=0;a<ACTIONS;a++)out[a]=sums[orbits[a]]/counts[orbits[a]];
    return out;
  }
};
inline CanonicalHand canonicalise(const Hand & input){
  CanonicalHand out;SuitMasks masks{};
  std::array<std::array<int,13>,4> position{};for(auto & row:position)row.fill(-1);
  for(int i=0;i<7;i++){
    const auto suit_bits=input[i].get_suit_bits(),rank_bits=input[i].get_rank_bits();
    if(!std::has_single_bit(suit_bits)||!std::has_single_bit(rank_bits)||rank_bits>=8192||suit_bits>8)throw std::invalid_argument("Invalid natural hand card");
    const int suit=input[i].get_suit(),rank=input[i].get_rank();
    if(position[suit][rank]>=0)throw std::invalid_argument("Duplicate hand card");
    position[suit][rank]=i;masks[suit]|=uint16_t(1<<rank);
  }
  std::array<int,4> suits{0,1,2,3};std::sort(suits.begin(),suits.end(),[&](int a,int b){return masks[a]!=masks[b]?masks[a]<masks[b]:a<b;});
  int n=0;
  for(int canonical_suit=0;canonical_suit<4;canonical_suit++){
    const int suit=suits[canonical_suit];out.masks[canonical_suit]=masks[suit];out.suit_to_canonical[suit]=uint8_t(canonical_suit);
    for(int rank=0;rank<13;rank++)if(position[suit][rank]>=0){const int p=position[suit][rank];out.input_to_canonical[p]=uint8_t(n);out.canonical_to_input[n++]=uint8_t(p);}
  }
  out.index=HandIndexer::instance().rank(out.masks);out.orbit=HandIndexer::orbit_size(out.masks);return out;
}
}
#endif
