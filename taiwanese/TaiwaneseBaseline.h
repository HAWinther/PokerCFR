#ifndef POKERCFR_TAIWANESEBASELINE_H
#define POKERCFR_TAIWANESEBASELINE_H
#include <cmath>
#include <string>
#include <sstream>
#include "TaiwaneseIndex.h"

namespace TAIWANESE {
inline Hand parse_hand(const std::string & text){
  Hand hand;std::istringstream stream(text);std::string token;int n=0;
  while(stream>>token){
    if(n==7||token.size()!=2||std::string("A23456789TJQK").find(token[0])==std::string::npos||std::string("shcd").find(token[1])==std::string::npos)throw std::invalid_argument("Use seven natural cards, e.g. As Ah Kd Qc Js Th 9d");
    hand[n++]=Card(token);
  }
  if(n!=7)throw std::invalid_argument("Expected seven cards");
  (void)canonicalise(hand);return hand;
}
class ConditionalDealer {
  Hand hero_;
  std::array<int,45> remaining_{};
public:
  explicit ConditionalDealer(const Hand & hero):hero_(hero){
    (void)canonicalise(hero);uint64_t used=0;for(const auto & c:hero)used|=uint64_t(1)<<card_id(c);
    int n=0;for(int id=0;id<52;id++)if(!(used&(uint64_t(1)<<id)))remaining_[n++]=id;
  }
  Deal deal(std::mt19937_64 & rng) const{
    auto deck=remaining_;
    for(int i=0;i<17;i++){const int j=std::uniform_int_distribution<int>(i,44)(rng);std::swap(deck[i],deck[j]);}
    Deal out;out.hands[0]=hero_;int n=0;for(auto & c:out.hands[1])c=Card(deck[n++]);for(auto & board:out.board)for(auto & c:board)c=Card(deck[n++]);return out;
  }
};
struct BaselineResult {
  uint32_t canonical_id=0;
  uint64_t samples=0;
  std::array<double,ACTIONS> mean{},standard_error{}; // original input-card action order
};
template<class Policy> inline BaselineResult estimate_set_values(const Hand & hero,uint64_t samples,uint64_t seed,const Rules & rules,Policy opponent_policy){
  if(samples<2)throw std::invalid_argument("Baseline needs at least two deals");
  rules.validate();
  const auto canonical=canonicalise(hero);const auto orbits=canonical.action_orbits();
  std::array<int,ACTIONS> sizes{};for(auto orbit:orbits)++sizes[orbit];
  std::array<double,ACTIONS> mean{},m2{};
  ConditionalDealer dealer(hero);std::mt19937_64 rng(seed);
  for(uint64_t i=0;i<samples;i++){
    const auto deal=dealer.deal(rng);const auto matrix=payoff_matrix(evaluate(deal,rules),rules);
    const auto values=mixture_values(matrix,opponent_policy(deal.hands[1]),0);
    // The caller supplies a suit-invariant opponent policy. Project within stabiliser
    // orbits per trial before computing variances, preserving the estimator's sampling uncertainty.
    std::array<double,ACTIONS> sums{};
    for(int a=0;a<ACTIONS;a++)sums[orbits[canonical.canonical_action(a)]]+=values[a];
    for(int a=0;a<ACTIONS;a++){
      const auto ca=canonical.canonical_action(a);const double value=sums[orbits[ca]]/sizes[orbits[ca]];
      const double delta=value-mean[a];mean[a]+=delta/double(i+1);m2[a]+=delta*(value-mean[a]);
    }
  }
  BaselineResult out;out.canonical_id=canonical.index;out.samples=samples;out.mean=mean;
  for(int a=0;a<ACTIONS;a++)out.standard_error[a]=std::sqrt(std::max(0.0,m2[a])/double(samples-1)/double(samples));
  return out;
}
inline BaselineResult uniform_set_baseline(const Hand & hero,uint64_t samples,uint64_t seed=42,const Rules & rules={}){
  return estimate_set_values(hero,samples,seed,rules,[](const Hand &){std::array<double,ACTIONS> uniform{};uniform.fill(1.0/ACTIONS);return uniform;});
}
inline std::string set_text(const Hand & hand,int action){
  const auto & a=actions().at(size_t(action));std::string text=hand[a.top].get_card_string()+" /";
  for(auto i:a.middle)text+=" "+hand[i].get_card_string();
  text+=" /";
  for(auto i:a.bottom)text+=" "+hand[i].get_card_string();
  return text;
}
}
#endif
