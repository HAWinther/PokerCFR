#ifndef POKERCFR_SIMULTANEOUS_UPDATE_H
#define POKERCFR_SIMULTANEOUS_UPDATE_H
#include "ActionBuffer.h"
#include <algorithm>
#include <limits>
#include <random>

namespace MCCFR::detail {
inline uint64_t sampler_seed(uint64_t seed,int thread){
  if(seed==0)seed=(uint64_t(std::random_device{}())<<32)^std::random_device{}();
  return seed*0x9E3779B97F4A7C15ULL+uint64_t(thread)*0xD1B54A32D192ED03ULL+1;
}
// Counter-seeded extra chance draws do not consume the original hero-deal stream.
inline uint64_t conditional_seed(uint64_t seed,int64_t iteration,int player){
  uint64_t x=seed^(uint64_t(iteration)*0x9E3779B97F4A7C15ULL)^(uint64_t(player+1)*0xD1B54A32D192ED03ULL);
  x=(x^(x>>30))*0xBF58476D1CE4E5B9ULL;x=(x^(x>>27))*0x94D049BB133111EBULL;return x^(x>>31);
}
// Shared by the dense and bounded disk solvers. Storage callbacks snapshot a row's regret policy
// and apply the resulting float updates. No row reference survives another storage lookup.
template<class Game,class Snapshot,class Update>
void shared_simultaneous_update(const Game & game,const typename Game::State & state,int player,
                                int64_t iteration,int64_t warmup,Snapshot snapshot,Update update){
  constexpr size_t inactive=std::numeric_limits<size_t>::max();
  const size_t own=game.simultaneous_infoset(state,player),other=game.simultaneous_infoset(state,1-player);
  const size_t rows=game.num_infosets();const int actions=game.max_actions();
  if((own>=rows&&own!=inactive)||(other>=rows&&other!=inactive))throw std::invalid_argument("Invalid shared infoset");
  ActionBuffer<double> sigma(actions),opponent(actions),values(actions);
  auto read=[&](size_t row,int seat,double * out){
    if(row==inactive)std::fill(out,out+actions,1.0/actions);else snapshot(row,out);
    game.simultaneous_project(state,seat,out);
  };
  // Both snapshots precede any write, including when the two hands share a row.
  read(own,player,sigma.data());read(other,1-player,opponent.data());
  if(own==inactive)return;
  game.simultaneous_values(state,player,opponent.data(),values.data());
  double value=0;for(int a=0;a<actions;a++)value+=sigma.data()[a]*values.data()[a];
  update(own,sigma.data(),values.data(),value,iteration>warmup);
}
// Conditional chance batches keep the hero hand and both policies fixed until one update.
// The caller must return states with the same private action order, not just the same row ID.
// K=1 deliberately calls the original path, preserving every arithmetic/RNG operation.
template<class Game,class Next,class Snapshot,class Update>
void shared_conditional_update(const Game & game,const typename Game::State & first,int player,
                               int64_t iteration,int64_t warmup,unsigned batch,Next next,
                               Snapshot snapshot,Update update){
  if(batch<1||batch>256)throw std::invalid_argument("Conditional batch size must be 1..256");
  if(batch==1){shared_simultaneous_update(game,first,player,iteration,warmup,snapshot,update);return;}
  constexpr size_t inactive=std::numeric_limits<size_t>::max();
  const size_t own=game.simultaneous_infoset(first,player),rows=game.num_infosets();const int actions=game.max_actions();
  if(own>=rows&&own!=inactive)throw std::invalid_argument("Invalid conditional hero infoset");
  if(own==inactive)return;
  ActionBuffer<double> sigma(actions),opponent(actions),values(actions),mean(actions);
  snapshot(own,sigma.data());game.simultaneous_project(first,player,sigma.data());
  std::fill(mean.data(),mean.data()+actions,0.0);
  auto add=[&](const typename Game::State & state){
    if(game.simultaneous_infoset(state,player)!=own)throw std::invalid_argument("Conditional batch changed the observed hero hand");
    const size_t other=game.simultaneous_infoset(state,1-player);
    if(other>=rows&&other!=inactive)throw std::invalid_argument("Invalid conditional opponent infoset");
    if(other==inactive)std::fill(opponent.data(),opponent.data()+actions,1.0/actions);else snapshot(other,opponent.data());
    game.simultaneous_project(state,1-player,opponent.data());
    game.simultaneous_values(state,player,opponent.data(),values.data());
    for(int a=0;a<actions;a++)mean.data()[a]+=values.data()[a];
  };
  add(first);for(unsigned i=1;i<batch;i++)add(next());
  double value=0;
  for(int a=0;a<actions;a++){mean.data()[a]/=batch;value+=sigma.data()[a]*mean.data()[a];}
  update(own,sigma.data(),mean.data(),value,iteration>warmup);
}

}
#endif
