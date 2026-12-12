#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include "TaiwaneseIndex.h"
#include "TaiwaneseBaseline.h"
#include "TaiwaneseCanonicalGame.h"
void check_index(bool ok,const char * message){if(!ok)throw std::runtime_error(message);}
int main(){try{
  using namespace TAIWANESE;
  const auto & index=HandIndexer::instance();
  check_index(index.size()==HandIndexer::HANDS&&HandIndexer::burnside_count()==HandIndexer::HANDS,"Independent canonical count");
  std::mt19937_64 rng(43);
  for(int n=0;n<2000;n++){
    const auto id=std::uniform_int_distribution<uint32_t>(0,index.size()-1)(rng);const auto masks=index.unrank(id);
    check_index(index.rank(masks)==id,"Dense rank/unrank");
    const auto hand=HandIndexer::hand(masks);const auto canonical=canonicalise(hand);
    check_index(canonical.index==id&&canonical.masks==masks,"Hand reconstruction");
    for(int a=0;a<ACTIONS;a++)check_index(canonical.input_action(canonical.canonical_action(a))==a,"Action round trip");
  }
  const std::array<Hand,3> symmetry_hands{{
    {Card("As"),Card("Ah"),Card("2s"),Card("2h"),Card("3s"),Card("3h"),Card("Kd")},
    {Card("As"),Card("2s"),Card("Ah"),Card("2h"),Card("Ac"),Card("2c"),Card("Kd")},
    {Card("As"),Card("2s"),Card("3s"),Card("4s"),Card("5s"),Card("6s"),Card("7s")}
  }};
  std::array<double,ACTIONS> raw{};for(int a=0;a<ACTIONS;a++)raw[a]=(a+1)/5565.0;
  for(const auto & hand:symmetry_hands){
    const auto canonical=canonicalise(hand);const auto projected=canonical.project_suit_invariant(raw);
    double mass=0;for(double p:projected)mass+=p;check_index(std::abs(mass-1)<1e-12,"Projection changed probability mass");
    const auto twice=canonical.project_suit_invariant(projected);
    for(int a=0;a<ACTIONS;a++)check_index(std::abs(twice[a]-projected[a])<1e-15,"Projection not idempotent");
    std::set<std::array<int,7>> physical_orbit;std::array<int,4> suits{0,1,2,3};
    do{
      Hand relabel=hand;std::array<int,7> key{};
      for(int i=0;i<7;i++){relabel[i]=Card(hand[i].get_rank(),suits[hand[i].get_suit()]);key[i]=card_id(relabel[i]);}
      std::sort(key.begin(),key.end());physical_orbit.insert(key);const auto other=canonicalise(relabel);
      check_index(other.index==canonical.index&&other.orbit==canonical.orbit,"Suit-invariant class");
      const auto q=other.project_suit_invariant(raw);
      for(int a=0;a<ACTIONS;a++)check_index(std::abs(projected[canonical.canonical_action(a)]-q[other.canonical_action(a)])<1e-12,"Suit stabiliser changed physical policy");
    }while(std::next_permutation(suits.begin(),suits.end()));
    check_index(physical_orbit.size()==canonical.orbit,"Orbit multiplicity");
  }
  // All 7! input-card orders for a hand with a nontrivial suit stabiliser.
  const auto hand=symmetry_hands[0];const auto canonical=canonicalise(hand);std::array<int,7> order{0,1,2,3,4,5,6};int permutations=0;
  do{
    Hand shuffled;std::array<uint8_t,7> old_to_new{};
    for(int i=0;i<7;i++){shuffled[i]=hand[order[i]];old_to_new[order[i]]=uint8_t(i);}
    const auto other=canonicalise(shuffled);check_index(other.index==canonical.index,"Input order changed ID");
    for(int a=0;a<ACTIONS;a++)check_index(other.canonical_action(mapped_action(a,old_to_new))==canonical.canonical_action(a),"Input order changed action meaning");
    ++permutations;
  }while(std::next_permutation(order.begin(),order.end()));
  check_index(permutations==5040,"Card permutation coverage");
  // Map both the queried hand and board through the hand's suit map.
  for(int n=0;n<50;n++){
    const auto deal=random_deal(rng);const auto c=canonicalise(deal.hands[0]);const auto canonical_hand=HandIndexer::hand(c.masks);Board board=deal.board[0];
    for(auto & card:board)card=Card(card.get_rank(),c.suit_to_canonical[card.get_suit()]);
    const auto physical=evaluate_parts(deal.hands[0],deal.board[0]),mapped=evaluate_parts(canonical_hand,board);
    for(int a=0;a<ACTIONS;a++)check_index(action_ranks(physical,a).ranks==action_ranks(mapped,c.canonical_action(a)).ranks,"Mapped action changed poker ranks");
  }
  const auto fixed=parse_hand("As Ah 2s 2h 3s 3h Kd");ConditionalDealer dealer(fixed);
  for(int i=0;i<100;i++){const auto d=dealer.deal(rng);validate(d);for(int c=0;c<7;c++)check_index(card_id(d.hands[0][c])==card_id(fixed[c]),"Conditional deal changes hero");}
  const auto baseline=uniform_set_baseline(fixed,100,42);const auto repeat=uniform_set_baseline(fixed,100,42);
  check_index(baseline.mean==repeat.mean&&baseline.standard_error==repeat.standard_error,"Baseline reproducibility");
  const auto fc=canonicalise(fixed);const auto orbits=fc.action_orbits();
  for(int a=0;a<ACTIONS;a++){
    check_index(std::isfinite(baseline.mean[a])&&std::abs(baseline.mean[a])<=20&&std::isfinite(baseline.standard_error[a])&&baseline.standard_error[a]>=0,"Invalid baseline moments");
    for(int b=0;b<ACTIONS;b++)if(orbits[fc.canonical_action(a)]==orbits[fc.canonical_action(b)])check_index(std::abs(baseline.mean[a]-baseline.mean[b])<1e-12,"Baseline violates suit stabiliser");
  }
  CanonicalGame game(8);CanonicalSolver solver(game);solver.iterate(40,1,44);
  const auto deployed=frozen_policy(game,solver,fixed);double total=0;for(double p:deployed){check_index(p>=0&&std::isfinite(p),"Invalid frozen policy");total+=p;}check_index(std::abs(total-1)<1e-10,"Frozen policy mass");
  CanonicalGame dense_game(8,{},true);CanonicalSolver dense_solver(dense_game);dense_solver.iterate(40,1,44);
  for(size_t i=0;i<game.num_infosets();i++)check_index(solver.average_strategy(i,ACTIONS)==dense_solver.average_strategy(i,ACTIONS),"Dense/sampled CFR trajectories disagree");
  // Check canonical/physical action mapping against the ordinary terminal-utility API.
  for(const auto * model:std::array<const CanonicalGame *,2>{&game,&dense_game})for(int trial=0;trial<8;trial++){
    const auto state=model->deal(rng);
    for(int player=0;player<2;player++){
      auto private_state=state;private_state.stage=player;
      check_index(model->simultaneous_infoset(state,player)==model->infoset(private_state),"Mixture private infoset mapping");
      std::array<double,ACTIONS> q{},values{};for(int a=0;a<ACTIONS;a++)q[a]=(a+1)/5565.0;
      model->simultaneous_values(state,player,q.data(),values.data());
      for(int a=0;a<ACTIONS;a++){
        double expected=0;
        for(int b=0;b<ACTIONS;b++){
          auto terminal=state;model->apply(terminal,player==0?a:b);model->apply(terminal,player==0?b:a);
          expected+=q[b]*model->utility(terminal,player);
        }
        check_index(std::abs(values[a]-expected)<1e-10,"Canonical mixture EV versus direct action enumeration");
      }
    }
  }
  CanonicalSolver full(game),full_dense(dense_game);full.iterate_full_mixture(40,1,44);full_dense.iterate_full_mixture(40,1,44);
  for(size_t i=0;i<game.num_infosets();i++){
    check_index(full.current_strategy(i,ACTIONS)==full_dense.current_strategy(i,ACTIONS),"Dense/on-demand mixture regrets disagree");
    check_index(full.average_strategy(i,ACTIONS)==full_dense.average_strategy(i,ACTIONS),"Dense/on-demand mixture averages disagree");
  }
  auto sampled=game.deal(rng);const auto i0=game.infoset(sampled);sampled.stage=1;sampled.chosen[0]=0;const auto i1=game.infoset(sampled);sampled.chosen[0]=104;check_index(game.infoset(sampled)==i1,"Canonical game leaks first action");
  check_index(i0<game.buckets()&&i1>=game.buckets(),"Seat-separated infosets");
  sampled.stage=0;sampled.chosen={-1,-1};game.apply(sampled,104);game.apply(sampled,34);
  const int pa=sampled.data->canonical[0].input_action(104),pb=sampled.data->canonical[1].input_action(34);
  check_index(game.utility(sampled,0)==payoff(sampled.data->parts,pa,pb)&&game.utility(sampled,0)==-game.utility(sampled,1),"Canonical matrix action mapping");
  auto symmetry=fixed;for(auto & c:symmetry)c=Card(c.get_rank(),(c.get_suit()+1)%4);const auto other_policy=frozen_policy(game,solver,symmetry);
  for(int a=0;a<ACTIONS;a++)check_index(std::abs(deployed[a]-other_policy[a])<1e-12,"Deployed policy breaks suit invariance");
  const auto response=evaluate_response(game,solver,3,3,3,45);check_index(std::isfinite(response.gain)&&std::isfinite(response.standard_error),"Holdout response plumbing");
  bool rejected=false;try{index.unrank(index.size());}catch(const std::out_of_range &){rejected=true;}check_index(rejected,"Invalid ID accepted");
  auto duplicate=hand;duplicate[1]=duplicate[0];rejected=false;try{canonicalise(duplicate);}catch(const std::invalid_argument &){rejected=true;}check_index(rejected,"Duplicate hand accepted");
  std::cout<<"Taiwanese index tests passed: "<<index.size()<<" classes, 24 suit permutations, 5040 card orders, action/stabiliser checks\n";return 0;
}catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}}
