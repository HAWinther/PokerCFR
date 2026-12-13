#ifndef POKERCFR_TAIWANESESHAREDGAME_H
#define POKERCFR_TAIWANESESHAREDGAME_H
#include "TaiwaneseCanonicalGame.h"

namespace TAIWANESE {
// Exact private-hand rows, shared by the two symmetric seats. A validation window learns only
// [first_id, first_id+rows); every other hand plays uniformly. IDs are never folded together.
class SharedCanonicalGame : public CanonicalGame {
public:
  static constexpr bool shared_simultaneous_policy=true;
  explicit SharedCanonicalGame(size_t rows=HandIndexer::HANDS,uint32_t first_id=0,Rules rules={})
    :CanonicalGame(1,rules),rows_(rows),first_(first_id){
    if(!rows||first_id>=HandIndexer::HANDS||rows>HandIndexer::HANDS-first_id)
      throw std::invalid_argument("Invalid exact-hand window");
  }
  std::string name() const{
    const auto & r=rules();
    return "Taiwanese shared-exact v1 index-v1 projection-v1 first="+std::to_string(first_)+" rows="+std::to_string(rows_)+" boards="+std::to_string(r.boards)+" weights="+std::to_string(r.weights[0])+","+std::to_string(r.weights[1])+","+std::to_string(r.weights[2])+" scoop="+std::to_string(r.scoop);
  }
  size_t num_infosets() const{return rows_;}
  uint32_t first_id() const{return first_;}
  bool full_resolution() const{return first_==0&&rows_==HandIndexer::HANDS;}
  size_t row(uint32_t id) const{
    return id>=first_&&uint64_t(id)-first_<rows_?size_t(id-first_):MCCFR::Solver<SharedCanonicalGame>::inactive_infoset;
  }
  size_t infoset(const State & s) const{return simultaneous_infoset(s,s.stage);}
  size_t simultaneous_infoset(const State & s,int player) const{
    if(!s.data||player<0||player>1)throw std::invalid_argument("Invalid shared infoset");
    return row(s.data->canonical[player].index);
  }
  void simultaneous_project(const State & s,int player,double * values) const{
    const auto & canonical=s.data->canonical[player];
    bool nontrivial=false;
    for(int suit=0;suit<3;suit++)nontrivial|=canonical.masks[suit]&&canonical.masks[suit]==canonical.masks[suit+1];
    if(!nontrivial)return;
    std::array<double,ACTIONS> raw{};std::copy(values,values+ACTIONS,raw.begin());
    const auto projected=canonical.project_suit_invariant(raw);std::copy(projected.begin(),projected.end(),values);
  }
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const{
    CanonicalGame::simultaneous_values(s,player,opponent,values);
    // A legal policy treats suit-stabiliser-equivalent sets alike. Each orbit's average EV
    // is its regret-matching action value; projecting only the exported policy would not suffice.
    simultaneous_project(s,player,values);
  }
private:
  size_t rows_;uint32_t first_;
};
class SharedCanonicalSolver:public MCCFR::Solver<SharedCanonicalGame> {
public:
  // Require an explicit budget at the primary shared-table API.
  SharedCanonicalSolver(const SharedCanonicalGame & game,size_t max_table_bytes)
    :MCCFR::Solver<SharedCanonicalGame>(game,max_table_bytes){}
};
template<class Solver> inline std::array<double,ACTIONS> frozen_policy(const SharedCanonicalGame & game,const Solver & solver,const Hand & hand){
  const auto canonical=canonicalise(hand);const size_t row=game.row(canonical.index);
  std::array<double,ACTIONS> average{};
  if(row==SharedCanonicalSolver::inactive_infoset)average.fill(1.0/ACTIONS);
  else solver.average_strategy(row,ACTIONS,average.data());
  average=canonical.project_suit_invariant(average);
  std::array<double,ACTIONS> physical{};
  for(int a=0;a<ACTIONS;a++)physical[a]=average[canonical.canonical_action(a)];
  return physical;
}
}
#endif
