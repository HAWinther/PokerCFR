#ifndef POKERCFR_TAIWANESEMCCFR_H
#define POKERCFR_TAIWANESEMCCFR_H
#include <sstream>
#include <vector>
#include "Taiwanese.h"

namespace TAIWANESE {
// A bounded, explicit chance distribution for engine validation, NOT the full 52-card solve.
// The full solver will replace these finite type IDs with the canonical hand index.
class FiniteGame {
public:
  struct Sample { Deal deal; std::array<size_t,2> type; };
  struct State { size_t sample=0; int stage=0; std::array<int,2> chosen{-1,-1}; };
  FiniteGame(std::vector<Sample> samples,size_t types,std::vector<int> legal={},Rules rules={})
    : samples_(std::move(samples)),types_(types),legal_(std::move(legal)),rules_(rules) {
    rules_.validate();
    if(samples_.empty()||types_==0)throw std::invalid_argument("Empty finite game");
    if(legal_.empty()){legal_.resize(ACTIONS);std::iota(legal_.begin(),legal_.end(),0);}
    std::array<bool,ACTIONS> seen{};
    for(int a:legal_){if(a<0||a>=ACTIONS||seen[a])throw std::invalid_argument("Invalid legal action");seen[a]=true;}
    std::vector<Hand> observed(2*types_);std::vector<bool> assigned(2*types_,false);
    for(const auto & sample:samples_){
      validate(sample.deal,rules_);
      for(int p=0;p<2;p++){
        if(sample.type[p]>=types_)throw std::invalid_argument("Invalid private type");
        const auto id=size_t(p)*types_+sample.type[p];
        if(assigned[id])for(int c=0;c<7;c++)if(card_id(observed[id][c])!=card_id(sample.deal.hands[p][c]))throw std::invalid_argument("Private type changes observed cards");
        assigned[id]=true;observed[id]=sample.deal.hands[p];
      }
      matrices_.push_back(payoff_matrix(evaluate(sample.deal,rules_),rules_));
    }
  }
  std::string name() const {
    // Checkpoints must distinguish chance distributions, actions and scoring.
    uint64_t hash=14695981039346656037ULL;
    auto add=[&](uint64_t value){for(int i=0;i<8;i++){hash^=(value>>(i*8))&255;hash*=1099511628211ULL;}};
    add(types_);add(rules_.boards);add(rules_.scoop);for(int w:rules_.weights)add(w);for(int a:legal_)add(a);
    for(const auto & sample:samples_){for(auto t:sample.type)add(t);for(const auto & h:sample.deal.hands)for(const auto & c:h)add(card_id(c));for(int b=0;b<rules_.boards;b++)for(const auto & c:sample.deal.board[b])add(card_id(c));}
    return "Taiwanese finite v1 "+std::to_string(hash);
  }
  size_t num_infosets() const { return types_*2; }
  int max_actions() const { return int(legal_.size()); }
  State deal(std::mt19937_64 & rng) const { return {std::uniform_int_distribution<size_t>(0,samples_.size()-1)(rng),0,{-1,-1}}; }
  bool is_terminal(const State & s) const { return s.stage==2; }
  int current_player(const State & s) const { return s.stage; }
  int num_actions(const State &) const { return max_actions(); }
  void apply(State & s,int action) const {
    if(s.stage<0||s.stage>=2||action<0||action>=max_actions())throw std::invalid_argument("Illegal set");
    s.chosen[s.stage++]=action;
  }
  size_t infoset(const State & s) const {
    if(s.stage<0||s.stage>=2)throw std::invalid_argument("Terminal infoset");
    // No previous action, opponent cards, sampled board or chance index in this key.
    return size_t(s.stage)*types_+samples_.at(s.sample).type[s.stage];
  }
  size_t simultaneous_infoset(const State & s,int player) const {
    if(player<0||player>1)throw std::invalid_argument("Invalid simultaneous player");
    return size_t(player)*types_+samples_.at(s.sample).type[player];
  }
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const {
    if(player<0||player>1)throw std::invalid_argument("Invalid simultaneous player");
    const int n=max_actions();
    for(int a=0;a<n;a++){
      values[a]=0;
      for(int b=0;b<n;b++)values[a]+=opponent[b]*(player==0?payoff_at(s.sample,a,b):-payoff_at(s.sample,b,a));
    }
  }
  double utility(const State & s,int player) const {
    if(!is_terminal(s)||player<0||player>1)throw std::invalid_argument("Nonterminal payoff");
    const int value=matrices_.at(s.sample)[legal_.at(s.chosen[0])*ACTIONS+legal_.at(s.chosen[1])];
    return player==0?value:-value;
  }
  const std::vector<Sample> & samples() const { return samples_; }
  size_t types() const { return types_; }
  int payoff_at(size_t sample,int a,int b) const { return matrices_.at(sample)[legal_.at(a)*ACTIONS+legal_.at(b)]; }
private:
  std::vector<Sample> samples_;
  size_t types_;
  std::vector<int> legal_;
  Rules rules_;
  std::vector<Matrix> matrices_;
};
inline FiniteGame toy_game(bool all_actions=false) {
  std::vector<FiniteGame::Sample> samples;
  for(int a=0;a<2;a++)for(int b=0;b<2;b++){
    Deal deal;
    for(int i=0;i<7;i++){deal.hands[0][i]=Card(a*7+i);deal.hands[1][i]=Card(14+b*7+i);}
    for(int board=0;board<2;board++)for(int i=0;i<5;i++)deal.board[board][i]=Card(28+board*5+i);
    samples.push_back({deal,{size_t(a),size_t(b)}});
  }
  return FiniteGame(std::move(samples),2,all_actions?std::vector<int>{}:std::vector<int>{0,34,104});
}
struct ExactReport { double value=0,br0=0,br1=0,exploitability=0; };
template<class Solver> ExactReport exact_report(const FiniteGame & game,const Solver & solver) {
  const int n=game.max_actions();const size_t types=game.types();
  std::vector<std::vector<double>> strategy(2*types);
  for(size_t i=0;i<2*types;i++)strategy[i]=solver.average_strategy(i,n);
  std::vector<std::vector<double>> values(2*types,std::vector<double>(n));ExactReport out;
  const double weight=1.0/game.samples().size();
  for(size_t k=0;k<game.samples().size();k++){
    const auto t=game.samples()[k].type;
    for(int a=0;a<n;a++)for(int b=0;b<n;b++){
      const double u=game.payoff_at(k,a,b)*weight;
      out.value+=u*strategy[t[0]][a]*strategy[types+t[1]][b];
      values[t[0]][a]+=u*strategy[types+t[1]][b];
      values[types+t[1]][b]-=u*strategy[t[0]][a];
    }
  }
  for(size_t t=0;t<types;t++){out.br0+=*std::max_element(values[t].begin(),values[t].end());out.br1+=*std::max_element(values[types+t].begin(),values[types+t].end());}
  out.exploitability=(out.br0+out.br1)/2;return out;
}
}
#endif
