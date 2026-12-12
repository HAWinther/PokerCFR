#ifndef POKERCFR_TAIWANESECANONICALGAME_H
#define POKERCFR_TAIWANESECANONICALGAME_H
#include <memory>
#include <functional>
#include "TaiwaneseBaseline.h"
#include "MCCFR.h"

namespace TAIWANESE {
// A deliberately bounded index-modulo abstraction. This is a pipeline experiment, NOT a full solve.
class CanonicalGame {
public:
  static constexpr size_t MAX_BUCKETS=65536;
  struct CachedDeal { Deal physical;std::array<CanonicalHand,2> canonical;PartTables parts;std::unique_ptr<Matrix> matrix; };
  struct State { std::shared_ptr<const CachedDeal> data;int stage=0;std::array<int,2> chosen{-1,-1}; };
  explicit CanonicalGame(size_t buckets=256,Rules rules={},bool dense=false):buckets_(buckets),rules_(rules),dense_(dense){
    rules_.validate();if(!buckets||buckets>MAX_BUCKETS)throw std::invalid_argument("Use 1..65536 abstraction buckets; full indexing is not enabled here");
  }
  std::string name() const{
    return "Taiwanese canonical-modulo v1 index-v1 buckets="+std::to_string(buckets_)+" boards="+std::to_string(rules_.boards)+" weights="+std::to_string(rules_.weights[0])+","+std::to_string(rules_.weights[1])+","+std::to_string(rules_.weights[2])+" scoop="+std::to_string(rules_.scoop);
  }
  size_t num_infosets() const{return 2*buckets_;}
  int max_actions() const{return ACTIONS;}
  size_t buckets() const{return buckets_;}
  const Rules & rules() const{return rules_;}
  State deal(std::mt19937_64 & rng) const{return prepare(random_deal(rng),rng);}
  State conditional_deal(const State & first,int player,std::mt19937_64 & rng) const{
    if(!first.data||player<0||player>1)throw std::invalid_argument("Invalid conditional deal");
    auto physical=ConditionalDealer(first.data->physical.hands[player]).deal(rng);
    if(player==1)std::swap(physical.hands[0],physical.hands[1]);
    return prepare(std::move(physical),rng,&first.data->canonical[player],player);
  }
  bool is_terminal(const State & s) const{return s.stage==2;}
  int current_player(const State & s) const{return s.stage;}
  int num_actions(const State &) const{return ACTIONS;}
  void apply(State & s,int action) const{
    if(s.stage<0||s.stage>1||action<0||action>=ACTIONS)throw std::invalid_argument("Illegal canonical action");
    s.chosen[s.stage++]=action;
  }
  size_t infoset(const State & s) const{
    if(s.stage<0||s.stage>1||!s.data)throw std::invalid_argument("Invalid canonical infoset");
    return size_t(s.stage)*buckets_+s.data->canonical[s.stage].index%buckets_;
  }
  size_t simultaneous_infoset(const State & s,int player) const{
    if(!s.data||player<0||player>1)throw std::invalid_argument("Invalid simultaneous infoset");
    return size_t(player)*buckets_+s.data->canonical[player].index%buckets_;
  }
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const{
    if(!s.data||player<0||player>1)throw std::invalid_argument("Invalid simultaneous payoff");
    // The utility matrix is in physical-card order; the CFR arrays use each hand's canonical order.
    std::array<double,ACTIONS> physical{};
    const auto & own=s.data->canonical[player];const auto & other=s.data->canonical[1-player];
    for(int a=0;a<ACTIONS;a++)physical[other.input_action(a)]=opponent[a];
    const auto matrix=s.data->matrix?*s.data->matrix:payoff_matrix(s.data->parts,rules_);
    const auto ev=mixture_values(matrix,physical,player);
    for(int a=0;a<ACTIONS;a++)values[a]=ev[own.input_action(a)];
  }
  double utility(const State & s,int player) const{
    if(!is_terminal(s)||!s.data||player<0||player>1)throw std::invalid_argument("Invalid canonical payoff");
    const int a=s.data->canonical[0].input_action(s.chosen[0]),b=s.data->canonical[1].input_action(s.chosen[1]);
    const int value=s.data->matrix?(*s.data->matrix)[a*ACTIONS+b]:payoff(s.data->parts,a,b,rules_);return player==0?value:-value;
  }
private:
  State prepare(Deal physical,std::mt19937_64 & rng,const CanonicalHand * anchor=nullptr,int player=0) const{
    auto data=std::make_shared<CachedDeal>();data->physical=std::move(physical);
    for(int p=0;p<2;p++){
      // A uniform private relabeling randomises equivalent canonicalisers. This makes each sampled
      // raw action implement its suit-stabiliser orbit mixture, rather than leaking arbitrary suit labels.
      std::array<int,4> suits{0,1,2,3};std::shuffle(suits.begin(),suits.end(),rng);Hand relabeled=data->physical.hands[p];
      for(auto & card:relabeled)card=Card(card.get_rank(),suits[card.get_suit()]);
      auto canonical=canonicalise(relabeled);const auto mapping=canonical.suit_to_canonical;
      for(int suit=0;suit<4;suit++)canonical.suit_to_canonical[suit]=mapping[suits[suit]];
      data->canonical[p]=canonical;
    }
    if(anchor)data->canonical[player]=*anchor;
    data->parts=evaluate(data->physical,rules_);
    if(dense_)data->matrix=std::make_unique<Matrix>(payoff_matrix(data->parts,rules_));
    return {std::move(data),0,{-1,-1}};
  }
  size_t buckets_;
  Rules rules_;
  bool dense_;
};
using CanonicalSolver=MCCFR::Solver<CanonicalGame>;
inline std::array<double,ACTIONS> frozen_policy(const CanonicalGame & game,const CanonicalSolver & solver,const Hand & hand){
  const auto canonical=canonicalise(hand);const auto bucket=canonical.index%game.buckets();
  const auto first=solver.average_strategy(bucket,ACTIONS),second=solver.average_strategy(game.buckets()+bucket,ACTIONS);
  std::array<double,ACTIONS> average{};
  for(int a=0;a<ACTIONS;a++)average[a]=(first[a]+second[a])/2;
  average=canonical.project_suit_invariant(average);
  std::array<double,ACTIONS> physical{};for(int a=0;a<ACTIONS;a++)physical[a]=average[canonical.canonical_action(a)];return physical;
}
struct ResponseReport { double gain=0,standard_error=0;uint64_t hands=0,selection_deals=0,holdout_deals=0; };
struct ResponseObservation { uint64_t index=0;uint32_t canonical_id=0;int action=0;double response_ev=0,policy_ev=0,gain=0; };
template<class Game,class Solver> inline ResponseReport evaluate_response(const Game & game,const Solver & solver,uint64_t hands,uint64_t selection_deals,uint64_t holdout_deals,uint64_t seed=123,const std::function<void(const ResponseObservation &)> & observe={}){
  if(hands<2||selection_deals<2||holdout_deals<2)throw std::invalid_argument("Response evaluation counts must be at least two");
  auto opponent=[&](const Hand & hand){return frozen_policy(game,solver,hand);};
  std::mt19937_64 rng(seed);double mean=0,m2=0;
  for(uint64_t i=0;i<hands;i++){
    const auto physical=random_deal(rng).hands[0];const auto canonical=canonicalise(physical);const auto hero=HandIndexer::hand(canonical.masks);
    // Selection is a fixed function of the observable canonical hand and a fixed global seed.
    const uint64_t selection_seed=uint64_t(canonical.index)*0x9E3779B97F4A7C15ULL+(seed^0xA0761D6478BD642FULL);
    const auto selected=estimate_set_values(hero,selection_deals,selection_seed,game.rules(),opponent);
    const int action=int(std::max_element(selected.mean.begin(),selected.mean.end())-selected.mean.begin());
    // Fresh inner samples evaluate the selected response and the frozen policy on common deals.
    const auto holdout=estimate_set_values(hero,holdout_deals,rng(),game.rules(),opponent);const auto policy=opponent(hero);
    double baseline=0;for(int a=0;a<ACTIONS;a++)baseline+=policy[a]*holdout.mean[a];const double gain=holdout.mean[action]-baseline;
    const double delta=gain-mean;mean+=delta/double(i+1);m2+=delta*(gain-mean);
    if(observe)observe({i,canonical.index,action,holdout.mean[action],baseline,gain});
  }
  return {mean,std::sqrt(std::max(0.0,m2)/double(hands-1)/double(hands)),hands,selection_deals,holdout_deals};
}
}
#endif
