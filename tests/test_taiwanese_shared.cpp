#include <cmath>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "TaiwaneseSharedGame.h"

namespace {
void check(bool ok,const char * message){if(!ok)throw std::runtime_error(message);}
// Symmetric zero-sum private-type game. Both seats use the same table, including identical rows.
struct SharedReference {
  static constexpr bool shared_simultaneous_policy=true;
  struct State { std::array<int,2> type; };
  size_t rows=2;
  std::string name() const{return "shared-reference-v1 rows="+std::to_string(rows);}
  size_t num_infosets() const{return rows;}
  int max_actions() const{return 3;}
  State deal(std::mt19937_64 & rng) const{return {{int(rng()%2),int(rng()%2)}};}
  State conditional_deal(const State & first,int player,std::mt19937_64 & rng) const{auto s=first;s.type[1-player]=int(rng()%2);return s;}
  size_t simultaneous_infoset(const State & s,int p) const{return size_t(s.type[p])<rows?size_t(s.type[p]):MCCFR::Solver<SharedReference>::inactive_infoset;}
  void simultaneous_project(const State &,int,double *) const{}
  static double utility(int own,int a,int other,int b){
    constexpr double matrix[3][3]={{0,2,-1},{-2,0,3},{1,-3,0}};
    return matrix[a][b]+(own-other)*((a+b)%3-1);
  }
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const{
    for(int a=0;a<3;a++){values[a]=0;for(int b=0;b<3;b++)values[a]+=opponent[b]*utility(s.type[player],a,s.type[1-player],b);}
  }
};
struct CorrelatedReference:SharedReference {
  std::string name() const{return "correlated-shared-reference-v1";}
  State deal(std::mt19937_64 & rng) const{const auto x=rng()%10;return x<4?State{{0,0}}:x==4?State{{0,1}}:x==5?State{{1,0}}:State{{1,1}};}
  State conditional_deal(const State & first,int player,std::mt19937_64 & rng) const{auto s=first;s.type[1-player]=(rng()%10<8)?s.type[player]:1-s.type[player];return s;}
};
void independent_updates(size_t rows){
  SharedReference game{rows};MCCFR::Solver<SharedReference> solver(game);
  solver.averaging_starts_at=5;solver.discount_interval=7;solver.discount_until=35;
  std::vector<std::array<float,3>> regrets(rows),sums(rows);
  auto policy=[&](int type){
    std::array<double,3> p{};double total=0;
    for(int a=0;a<3;a++){p[a]=size_t(type)<rows?std::max(0.0,double(regrets[type][a])):0;total+=p[a];}
    for(auto & x:p)x=total>0?x/total:1.0/3;return p;
  };
  int now=0;
  while(now<60){
    const int end=now<35?std::min(60,(now/7+1)*7):60;
    std::mt19937_64 rng((73+uint64_t(now))*0x9E3779B97F4A7C15ULL+1);
    for(int it=now+1;it<=end;it++)for(int player=0;player<2;player++){
      const auto s=game.deal(rng);const int own=s.type[player],other=s.type[1-player];
      const auto sigma=policy(own),opponent=policy(other); // Both snapshots precede a write, even if own==other.
      if(size_t(own)>=rows)continue;
      std::array<double,3> values{};double mean=0;
      for(int a=0;a<3;a++){
        for(int b=0;b<3;b++)values[a]+=opponent[b]*SharedReference::utility(own,a,other,b);
        mean+=sigma[a]*values[a];
      }
      for(int a=0;a<3;a++){regrets[own][a]+=float(values[a]-mean);if(it>5)sums[own][a]+=float(sigma[a]);}
    }
    now=end;
    if(now<=35&&now%7==0){const float f=float(double(now/7)/double(now/7+1));for(size_t row=0;row<rows;row++)for(int a=0;a<3;a++){regrets[row][a]*=f;sums[row][a]*=f;}}
  }
  solver.iterate_full_mixture(60,1,73);
  for(size_t row=0;row<rows;row++){
    const auto p=solver.current_strategy(row,3),q=solver.average_strategy(row,3);const auto expected=policy(int(row));
    double total=0;for(float x:sums[row])total+=x;
    for(int a=0;a<3;a++){
      check(std::abs(p[a]-expected[a])<1e-12,"Shared normal-form regret reference");
      check(std::abs(q[a]-sums[row][a]/total)<1e-12,"Shared own-policy averaging reference");
    }
    check(std::abs(total-solver.visits(row))<1e-12,"Shared visit weights");
  }
  bool rejected=false;try{solver.iterate(1,1,1);}catch(const std::invalid_argument &){rejected=true;}
  check(rejected,"Shared policy used generic external traversal");
}
std::vector<char> bytes(const std::filesystem::path & p){std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
void write(const std::filesystem::path & p,const std::vector<char> & data){std::ofstream out(p,std::ios::binary);out.write(data.data(),std::streamsize(data.size()));}
void checkpoint_tests(const std::filesystem::path & directory){
  SharedReference game;MCCFR::Solver<SharedReference> solver(game),restored(game);
  solver.averaging_starts_at=3;solver.iterate_full_mixture(80,1,4);
  const auto v1=directory/"legacy.mccfr",v2=directory/"checked.mccfr",bad=directory/"bad.mccfr";
  solver.save(v1.string());solver.save(v2.string(),true);
  for(const auto & path:{v1,v2}){
    restored.load(path.string());check(restored.iterations()==80&&restored.averaging_starts_at==3,"Checkpoint metadata");
    for(size_t row=0;row<2;row++)check(restored.current_strategy(row,3)==solver.current_strategy(row,3)&&restored.average_strategy(row,3)==solver.average_strategy(row,3),"Streaming checkpoint round trip");
  }
  // Reject corruption/truncation/trailing data before changing an already trained solver.
  const auto good=bytes(v2);std::vector<std::vector<char>> malformed;
  for(size_t length:{size_t(0),size_t(7),size_t(30),good.size()-1})malformed.emplace_back(good.begin(),good.begin()+length);
  malformed.push_back(good);malformed.back().push_back('x');
  malformed.push_back(good);malformed.back()[good.size()-9]^=1; // A finite float bit flip must fail the checksum.
  malformed.push_back(good);malformed.back().back()^=1;
  for(const auto & data:malformed){
    write(bad,data);bool rejected=false;
    try{restored.load(bad.string());}catch(const std::runtime_error &){rejected=true;}
    check(rejected,"Malformed checked checkpoint accepted");
    check(restored.iterations()==80&&restored.averaging_starts_at==3,"Failed load changed counters");
    for(size_t row=0;row<2;row++)check(restored.current_strategy(row,3)==solver.current_strategy(row,3)&&restored.average_strategy(row,3)==solver.average_strategy(row,3),"Failed load changed tables");
  }
  // A manually written legacy NaN or negative average is rejected even without a checksum.
  auto legacy=bytes(v1);const size_t payload=legacy.size()-12*sizeof(float);
  for(bool negative:{false,true}){
    auto invalid=legacy;const float value=negative?-1.0f:std::numeric_limits<float>::quiet_NaN();
    std::memcpy(invalid.data()+payload+(negative?6*sizeof(float):0),&value,sizeof value);write(bad,invalid);
    bool rejected=false;try{restored.load(bad.string());}catch(const std::runtime_error &){rejected=true;}check(rejected,"Invalid legacy table value accepted");
  }
  SharedReference other{1};MCCFR::Solver<SharedReference> wrong(other);bool rejected=false;
  try{wrong.load(v2.string());}catch(const std::runtime_error &){rejected=true;}check(rejected,"Wrong shared game checkpoint accepted");
  // Exercise several chunks and a partial final chunk, beyond the 64 KiB scratch buffer.
  TAIWANESE::SharedCanonicalGame larger(257);TAIWANESE::SharedCanonicalSolver large(larger,257*105*8),copy(larger,257*105*8);
  const auto chunkfile=directory/"chunks.mccfr";large.save(chunkfile.string());auto data=bytes(chunkfile);
  const size_t entries=257*105,begin=data.size()-2*entries*sizeof(float);
  for(int table=0;table<2;table++)for(size_t offset:{size_t(0),size_t(16383),size_t(16384),entries-1}){
    const float value=float(offset+1+table);std::memcpy(data.data()+begin+(table*entries+offset)*sizeof(float),&value,sizeof value);
  }
  write(chunkfile,data);large.load(chunkfile.string());large.save(chunkfile.string(),true);copy.load(chunkfile.string());
  for(size_t row=0;row<257;row++)check(large.current_strategy(row,105)==copy.current_strategy(row,105)&&large.average_strategy(row,105)==copy.average_strategy(row,105),"Multi-chunk streaming round trip");
}
// Force a real same-canonical-hand collision, with disjoint physical cards and a nontrivial stabiliser.
class CollisionGame:public TAIWANESE::SharedCanonicalGame {
public:
  static TAIWANESE::Hand hero(){return TAIWANESE::parse_hand("As Ah 2s 2h 3s 3h Kd");}
  CollisionGame():SharedCanonicalGame(1,TAIWANESE::canonicalise(hero()).index){}
  State deal(std::mt19937_64 & rng) const{
    auto cache=std::make_shared<CachedDeal>();cache->physical.hands[0]=hero();
    cache->physical.hands[1]=TAIWANESE::parse_hand("Ac Ad 2c 2d 3c 3d Kh");
    std::vector<TAIWANESE::Card> remaining;
    for(int c=0;c<52;c++){
      bool used=false;for(const auto & hand:cache->physical.hands)for(const auto & card:hand)used|=TAIWANESE::card_id(card)==c;
      if(!used)remaining.emplace_back(c);
    }
    std::shuffle(remaining.begin(),remaining.end(),rng);
    for(int b=0;b<2;b++)for(int c=0;c<5;c++)cache->physical.board[b][c]=remaining[b*5+c];
    for(int player=0;player<2;player++)cache->canonical[player]=TAIWANESE::canonicalise(cache->physical.hands[player]);
    cache->parts=TAIWANESE::evaluate(cache->physical);return {cache,0,{-1,-1}};
  }
};
}
int main(){try{
  using namespace TAIWANESE;
  independent_updates(2);independent_updates(1);
  SharedReference reference;MCCFR::Solver<SharedReference> learned(reference);learned.iterate_full_mixture(200000,1,7);
  double response=0;
  for(int own=0;own<2;own++){
    double best=-1e100;
    for(int a=0;a<3;a++){
      double ev=0;for(int other=0;other<2;other++){const auto q=learned.average_strategy(other,3);for(int b=0;b<3;b++)ev+=0.5*q[b]*SharedReference::utility(own,a,other,b);}
      best=std::max(best,ev);
    }
    response+=0.5*best;
  }
  check(response>=-1e-10&&response<0.05,"Shared finite-game exact best-response convergence");
  CorrelatedReference correlated;MCCFR::Solver<CorrelatedReference> conditional(correlated);conditional.iterate_conditional_mixture(100000,8,31);
  double conditional_gap=0;
  for(int own=0;own<2;own++){
    double best=-1e100;
    for(int a=0;a<3;a++){
      double ev=0;
      for(int other=0;other<2;other++){
        const auto q=conditional.average_strategy(other,3);const double chance=own==other?0.8:0.2;
        for(int b=0;b<3;b++)ev+=chance*q[b]*SharedReference::utility(own,a,other,b);
      }
      best=std::max(best,ev);
    }
    conditional_gap+=0.5*best;
  }
  check(conditional_gap>=-1e-10&&conditional_gap<0.03,"Conditional batches fail the correlated private-type exact response gate");
  bool rejected=false;try{SharedCanonicalGame full;SharedCanonicalSolver denied(full,64*1024*1024);}catch(const std::invalid_argument &){rejected=true;}
  check(rejected,"Full table bypassed allocation budget");
  rejected=false;try{SharedReference giant{std::numeric_limits<size_t>::max()};MCCFR::Solver<SharedReference> denied(giant);}catch(const std::invalid_argument &){rejected=true;}check(rejected,"Table size overflow accepted");
  SharedCanonicalGame tiny(1,17);check(tiny.row(17)==0&&tiny.row(18)==SharedCanonicalSolver::inactive_infoset,"Exact window aliases unrelated hands");
  rejected=false;try{SharedCanonicalGame invalid(2,HandIndexer::HANDS-1);}catch(const std::invalid_argument &){rejected=true;}check(rejected,"Out-of-range hand window");
  CollisionGame collision;MCCFR::Solver<CollisionGame> solver(collision,105*8);std::mt19937_64 rng(41);
  auto state=collision.deal(rng);check(collision.simultaneous_infoset(state,0)==collision.simultaneous_infoset(state,1),"Collision fixture uses different rows");
  const auto orbits=state.data->canonical[0].action_orbits();bool nontrivial=false;for(int a=0;a<ACTIONS;a++)nontrivial|=orbits[a]!=a;check(nontrivial,"Collision fixture lacks suit symmetry");
  solver.iterate_full_mixture(80,1,41);
  const auto p=solver.current_strategy(0,ACTIONS),q=solver.average_strategy(0,ACTIONS);
  for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++)if(orbits[a]==orbits[b]){
    check(std::abs(p[a]-p[b])<1e-12,"Shared regrets violate suit stabiliser");
    check(std::abs(q[a]-q[b])<1e-12,"Shared average violates suit stabiliser");
  }
  solver.iterate_full_mixture(20,2,42);
  std::array<double,ACTIONS> projected{};solver.average_strategy(0,ACTIONS,projected.data());collision.simultaneous_project(state,0,projected.data());
  for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++)if(orbits[a]==orbits[b])check(std::abs(projected[a]-projected[b])<1e-12,"Concurrent shared policy projection");
  check(std::abs(solver.visits(0)-200)<0.001,"Same-row updates lost visits");
  // Independent orbit-average action values on the real disjoint-card collision fixture.
  for(int player=0;player<2;player++){
    std::array<double,ACTIONS> opponent{},values{},raw{},expected{};opponent[104]=1;
    collision.simultaneous_project(state,1-player,opponent.data());collision.simultaneous_values(state,player,opponent.data(),values.data());
    for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++){
      auto terminal=state;collision.apply(terminal,player==0?a:b);collision.apply(terminal,player==0?b:a);
      raw[a]+=opponent[b]*collision.utility(terminal,player);
    }
    const auto own_orbits=state.data->canonical[player].action_orbits();
    for(int a=0;a<ACTIONS;a++){
      int count=0;for(int b=0;b<ACTIONS;b++)if(own_orbits[a]==own_orbits[b]){expected[a]+=raw[b];++count;}
      expected[a]/=count;check(std::abs(values[a]-expected[a])<1e-10,"Shared projected values versus direct terminal/orbit oracle");
    }
  }
  // Physical conditional resampling retains the hero's cards and exact canonical action map.
  SharedCanonicalGame full_game;
  for(int trial=0;trial<8;trial++){
    const auto first=full_game.deal(rng);
    for(int player=0;player<2;player++)for(int j=0;j<4;j++){
      const auto sample=full_game.conditional_deal(first,player,rng);validate(sample.data->physical);
      check(full_game.simultaneous_infoset(sample,player)==full_game.simultaneous_infoset(first,player),"Conditional sample changed private row");
      for(int c=0;c<7;c++)check(card_id(sample.data->physical.hands[player][c])==card_id(first.data->physical.hands[player][c]),"Conditional hero cards changed");
      for(int a=0;a<ACTIONS;a++)check(sample.data->canonical[player].input_action(a)==first.data->canonical[player].input_action(a),"Conditional action order changed");
    }
  }
  // The batch update is the direct average of independently enumerated chance/action EVs.
  for(int player=0;player<2;player++){
    std::array<CanonicalGame::State,4> samples;samples[0]=full_game.deal(rng);
    for(int j=1;j<4;j++)samples[j]=full_game.conditional_deal(samples[0],player,rng);
    std::array<double,ACTIONS> actual{},expected{};unsigned next=1;bool updated=false;
    auto snapshot=[](size_t,double * out){for(int a=0;a<ACTIONS;a++)out[a]=(a+1)/5565.0;};
    MCCFR::detail::shared_conditional_update(full_game,samples[0],player,1,0,4,[&]{return samples[next++];},snapshot,
      [&](size_t,const double *,const double * values,double,bool average){check(average,"Batch averaging gate");std::copy(values,values+ACTIONS,actual.begin());updated=true;});
    for(const auto & sample:samples){
      std::array<double,ACTIONS> opponent{},raw{};snapshot(0,opponent.data());full_game.simultaneous_project(sample,1-player,opponent.data());
      for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++){
        auto terminal=sample;full_game.apply(terminal,player==0?a:b);full_game.apply(terminal,player==0?b:a);raw[a]+=opponent[b]*full_game.utility(terminal,player);
      }
      full_game.simultaneous_project(sample,player,raw.data());for(int a=0;a<ACTIONS;a++)expected[a]+=raw[a]/4;
    }
    check(updated&&next==4,"Conditional batch sample count");for(int a=0;a<ACTIONS;a++)check(std::abs(actual[a]-expected[a])<1e-10,"Conditional batch versus direct terminal oracle");
  }
  const auto directory=std::filesystem::temp_directory_path()/("taiwanese-shared-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directory(directory);
  try{checkpoint_tests(directory);}catch(...){std::filesystem::remove_all(directory);throw;}
  std::filesystem::remove_all(directory);
  std::cout<<"Shared exact-hand tests passed; finite-game exact response gap "<<response<<" points; correlated conditional gap "<<conditional_gap<<" points\n";return 0;
}catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}}
