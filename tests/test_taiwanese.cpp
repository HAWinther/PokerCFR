#include <cmath>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include "TaiwaneseMCCFR.h"
#include "MCCFR.h"
#include "BestResponse.h"

void check(bool value,const char * message){if(!value)throw std::runtime_error(message);}
// Independent direct normal-form updates, with float storage/rounding matching MCCFR.
// Neither the mixture hook nor the engine's regret/averaging updater is used here.
void check_full_mixture_reference(const TAIWANESE::FiniteGame & game){
  const int n=game.max_actions();const size_t size=game.num_infosets();
  std::vector<std::vector<float>> regrets(size,std::vector<float>(n)),sums=regrets;
  MCCFR::Solver<TAIWANESE::FiniteGame> solver(game);
  solver.averaging_starts_at=5;solver.discount_interval=7;solver.discount_until=35;
  constexpr int iterations=60;constexpr uint64_t seed=71;
  auto strategy=[&](size_t id){
    std::vector<double> out(n);double total=0;
    for(int a=0;a<n;a++){out[a]=std::max(0.0,double(regrets[id][a]));total+=out[a];}
    for(auto & p:out)p=total>0?p/total:1.0/n;return out;
  };
  // Reproduce only the documented chance stream and discount schedule, not the update implementation.
  int now=0;
  while(now<iterations){
    const int end=now<35?std::min(iterations,(now/7+1)*7):iterations;
    std::mt19937_64 chance((seed+uint64_t(now))*0x9E3779B97F4A7C15ULL+1);
    for(int it=now+1;it<=end;it++)for(int player=0;player<2;player++){
      const auto sampled=game.deal(chance);auto own_state=sampled,other_state=sampled;
      own_state.stage=player;other_state.stage=1-player;
      const auto own=game.infoset(own_state),other=game.infoset(other_state);
      const auto sigma=strategy(own),opponent=strategy(other);std::vector<double> values(n);
      for(int a=0;a<n;a++)for(int b=0;b<n;b++){
        auto terminal=sampled;game.apply(terminal,player==0?a:b);game.apply(terminal,player==0?b:a);
        values[a]+=opponent[b]*game.utility(terminal,player);
      }
      double mean=0;for(int a=0;a<n;a++)mean+=sigma[a]*values[a];
      for(int a=0;a<n;a++)regrets[own][a]+=float(values[a]-mean);
      if(it>5)for(int a=0;a<n;a++)sums[other][a]+=float((player==0?n:1)*opponent[a]);
    }
    now=end;
    if(now<=35&&now%7==0){const float factor=float(double(now/7)/double(now/7+1));for(size_t i=0;i<size;i++)for(int a=0;a<n;a++){regrets[i][a]*=factor;sums[i][a]*=factor;}}
  }
  solver.iterate_full_mixture(iterations,1,seed);
  for(size_t i=0;i<size;i++){
    const auto expected=strategy(i),current=solver.current_strategy(i,n),average=solver.average_strategy(i,n);
    double total=0;for(float x:sums[i])total+=x;
    for(int a=0;a<n;a++){
      check(std::abs(current[a]-expected[a])<1e-12,"Full-mixture regrets disagree with direct normal form");
      check(std::abs(average[a]-(total>0?sums[i][a]/total:1.0/n))<1e-12,"Full-mixture averages disagree with direct normal form");
    }
    check(std::abs(solver.visits(i)-total)<1e-12,"Full-mixture average visit weights");
  }
  solver.prune_after=0;bool rejected=false;
  try{solver.iterate_full_mixture(1,1,1);}catch(const std::invalid_argument &){rejected=true;}
  check(rejected,"Full-mixture pruning must be rejected");
}
int main(){try{
  using namespace TAIWANESE;
  std::set<std::array<int,3>> partitions;
  for(const auto & a:actions()){
    int top=1<<a.top,middle=0,bottom=0;for(auto i:a.middle)middle|=1<<i;for(auto i:a.bottom)bottom|=1<<i;
    check((top|middle|bottom)==127 && !(top&middle) && !(top&bottom) && !(middle&bottom),"Invalid action partition");
    partitions.insert({top,middle,bottom});
  }
  check(partitions.size()==105,"Expected 105 unique partitions");
  std::set<int> pairs,bottoms;
  for(const auto & a:actions()){pairs.insert(pair_index(a.middle[0],a.middle[1]));bottoms.insert(bottom_index(a.bottom));}
  check(pairs.size()==21&&*pairs.rbegin()==20&&bottoms.size()==35&&*bottoms.rbegin()==34,"Part indexing");
  PartTables synthetic{};
  for(auto & board:synthetic[0]){board.top.fill(200);board.middle.fill(200);board.bottom.fill(200);}
  for(auto & board:synthetic[1]){board.top.fill(100);board.middle.fill(100);board.bottom.fill(100);}
  check(payoff(synthetic,0,0)==20,"Scoop +20");
  synthetic[0][0].top[actions()[0].top]=100;
  check(payoff(synthetic,0,0)==11,"Tie prevents scoop");
  for(auto & board:synthetic[0]){board.top.fill(100);board.middle.fill(100);board.bottom.fill(100);}
  check(payoff(synthetic,0,0)==0,"All ties");
  synthetic[0][0].top.fill(200);synthetic[0][0].middle.fill(200);synthetic[0][0].bottom.fill(200);
  Rules one;one.boards=1;check(payoff(synthetic,0,0,one)==14,"One-board scoop");
  Rules custom;custom.weights={2,3,5};custom.scoop=4;custom.boards=1;
  check(payoff(synthetic,0,0,custom)==14,"Configurable scoring");
  std::mt19937_64 rng(42);
  for(int trial=0;trial<30;trial++){
    auto deal=random_deal(rng);const auto parts=evaluate(deal),ref=evaluate(deal,{},true);
    for(int p=0;p<2;p++)for(int b=0;b<2;b++)check(parts[p][b].top==ref[p][b].top&&parts[p][b].middle==ref[p][b].middle&&parts[p][b].bottom==ref[p][b].bottom,"Independent rank oracle");
    for(int k=0;k<5;k++){const int a=int(rng()%105),b=int(rng()%105);check(payoff(parts,a,b)==reference_payoff(deal,a,b),"Direct chosen-set oracle");}
    const auto matrix=payoff_matrix(parts);
    check(matrix==payoff_matrix_reference(ref),"Part-comparison matrix vs direct scoring");
    for(const auto rules:std::array<Rules,2>{one,custom})check(payoff_matrix(parts,rules)==payoff_matrix_reference(ref,rules),"Custom matrix scoring");
    std::array<double,ACTIONS> uniform{};uniform.fill(1.0/ACTIONS);
    const auto first=mixture_values(matrix,uniform,0),second=mixture_values(matrix,uniform,1);double zero=0;
    for(int a=0;a<ACTIONS;a++){double sum=0;for(int b=0;b<ACTIONS;b++)sum+=matrix[a*ACTIONS+b]/double(ACTIONS);check(std::abs(first[a]-sum)<1e-10,"Full-mixture action EV");zero+=first[a]+second[a];}
    check(std::abs(zero)<1e-9,"Mixture payoff antisymmetry");
    auto swapped=deal;std::swap(swapped.hands[0],swapped.hands[1]);const auto reverse=payoff_matrix(evaluate(swapped));
    for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++)check(matrix[a*ACTIONS+b]==-reverse[b*ACTIONS+a],"Player swap antisymmetry");
    auto relabel=deal;for(auto & h:relabel.hands)for(auto & c:h)c=Card(c.get_rank(),(c.get_suit()+1)%4);for(auto & board:relabel.board)for(auto & c:board)c=Card(c.get_rank(),(c.get_suit()+1)%4);
    check(matrix==payoff_matrix(evaluate(relabel)),"Suit invariance");
    std::swap(relabel.board[0],relabel.board[1]);check(matrix==payoff_matrix(evaluate(relabel)),"Board order invariance");
  }
  // Board-playing Hold'em vs mandatory two-hole-card Omaha.
  Hand hand{Card("2h"),Card("3d"),Card("4c"),Card("5h"),Card("6d"),Card("7c"),Card("8h")};
  Board board{Card("As"),Card("Ks"),Card("Qs"),Card("Js"),Card("Ts")};
  const auto parts=evaluate_parts(hand,board);const auto ranked=action_ranks(parts,0);
  check(ranked.ranks[0]==ranked.ranks[1]&&ranked.ranks[2]<ranked.ranks[0],"Omaha must not play board");
  auto invalid=random_deal(rng);invalid.hands[1][0]=invalid.hands[0][0];bool threw=false;
  try{evaluate(invalid);}catch(const std::invalid_argument &){threw=true;}check(threw,"Duplicate-card rejection");
  auto game=toy_game(true);auto state=game.deal(rng);state.stage=1;state.chosen[0]=0;const auto info=game.infoset(state);state.chosen[0]=104;check(info==game.infoset(state),"Previous set leaked into infoset");
  // Keep own type/cards unchanged while opponent type and deal ID vary.
  FiniteGame::State hidden0{0,0,{-1,-1}},hidden1{1,0,{-1,-1}};
  check(game.infoset(hidden0)==game.infoset(hidden1),"Opponent type leaked into infoset");
  auto boardsChanged=game.samples();boardsChanged[1]=boardsChanged[0];std::swap(boardsChanged[1].deal.board[0],boardsChanged[1].deal.board[1]);
  FiniteGame sameHand(std::move(boardsChanged),2);check(sameHand.infoset(hidden0)==sameHand.infoset(hidden1),"Board/sample leaked into infoset");
  MCCFR::Solver<FiniteGame> solver(game);solver.iterate(300,1,42);
  for(size_t i=0;i<game.num_infosets();i++){const auto strategy=solver.average_strategy(i,105);double sum=0;for(double x:strategy){check(std::isfinite(x)&&x>=0,"Invalid 105-action policy");sum+=x;}check(std::abs(sum-1)<1e-10,"Policy normalisation");}
  solver.iterate(100,2,43);
  const auto checkpoint=std::filesystem::temp_directory_path()/("taiwanese-test-"+std::to_string(rng())+".mccfr");solver.save(checkpoint.string());MCCFR::Solver<FiniteGame> restored(game);restored.load(checkpoint.string());std::filesystem::remove(checkpoint);
  check(solver.average_strategy(0,105)==restored.average_strategy(0,105),"Checkpoint round trip");
  const auto expected=MCCFR::Solver<FiniteGame>::evaluate(game,solver,restored,10,1,8,false);check(std::isfinite(expected.first),"105-action exact policy traversal");
  using SP=MCCFR::StatePolicies<FiniteGame>;
  SP::Policy last=[](const FiniteGame::State &,int n,double * out){std::fill(out,out+n,0);out[n-1]=1;};
  const auto result=SP::evaluate(game,last,last,100,1,7);check(std::isfinite(result.first),"105-action sampled policy traversal");
  MCCFR::MonteCarloBR<FiniteGame> br(game,0,last,[&](const auto & s){return game.infoset(s);},game.num_infosets(),105);
  br.min_visits=1;const auto response=br.round(100,100,1,9);check(std::isfinite(response.gain),"105-action best response");
  check_full_mixture_reference(game);check_full_mixture_reference(toy_game());
  MCCFR::Solver<FiniteGame> mixture(game);mixture.iterate_full_mixture(100,2,63);
  for(size_t i=0;i<game.num_infosets();i++){
    const auto p=mixture.average_strategy(i,ACTIONS);double mass=0;
    for(double x:p){check(std::isfinite(x)&&x>=0,"Concurrent mixture policy");mass+=x;}
    check(std::abs(mass-1)<1e-10,"Concurrent mixture policy mass");
  }
  auto mixture_game=toy_game();MCCFR::Solver<FiniteGame> exact_actions(mixture_game);exact_actions.iterate_full_mixture(200000,1,42);
  const auto mixture_report=exact_report(mixture_game,exact_actions);
  check(std::abs(mixture_report.value+3)<0.001&&mixture_report.exploitability>=-1e-10&&mixture_report.exploitability<0.001,"Full-mixture finite-game LP value and exploitability");
  auto small=toy_game();MCCFR::Solver<FiniteGame> toy(small);toy.iterate(200000,1,42);const auto report=exact_report(small,toy);
  check(report.exploitability>=-1e-10&&report.exploitability<0.05,"Finite-game CFR convergence");
  std::cout<<"Taiwanese tests passed; finite-game value "<<report.value<<", exact exploitability "<<report.exploitability<<"\n";return 0;
}catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}}
