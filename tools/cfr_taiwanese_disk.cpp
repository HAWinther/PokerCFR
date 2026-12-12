#include <chrono>
#include <csignal>
#include <fstream>
#include <iomanip>
#include <iostream>
#include "TaiwaneseDiskSolver.h"
namespace {
volatile std::sig_atomic_t stopped=0;
void stop_handler(int){stopped=1;}
int64_t number(const char * text,int64_t minimum){size_t used=0;const std::string value=text;const auto n=std::stoll(value,&used);if(used!=value.size()||n<minimum)throw std::invalid_argument("Invalid number: "+value);return n;}
void report(const TAIWANESE::disk::CanonicalSolver & solver){
  const auto & s=solver.state();
  std::cout<<"iterations "<<s.iterations<<" eligible_hands "<<s.rows<<" stored_hands "<<s.stored<<" hand_updates "<<s.updates<<" averaging_updates "<<s.averaged<<" table_digest "<<s.digest<<" conditional_batch_size "<<s.batch_size<<" sampled_deals "<<s.sampled_deals<<"\n"
           <<"sqlite_heap_limit_bytes "<<solver.memory_limit()<<" sqlite_heap_peak_bytes "<<solver.memory_highwater()<<" sqlite_heap_used_bytes "<<solver.memory_used()<<" sqlite_cache_bytes "<<solver.cache_used()<<std::endl;
}
void variance(const TAIWANESE::SharedCanonicalGame & game,const TAIWANESE::disk::CanonicalSolver & solver,const TAIWANESE::Hand & hero,uint64_t groups,unsigned batch,uint64_t seed){
  if(batch<1||batch>256||groups<2||groups>std::numeric_limits<uint64_t>::max()/batch)throw std::invalid_argument("Invalid variance sample counts");
  const auto canonical=TAIWANESE::canonicalise(hero);const auto own=TAIWANESE::frozen_policy(game,solver,hero);
  TAIWANESE::ConditionalDealer dealer(hero);std::mt19937_64 rng(seed);
  std::array<double,TAIWANESE::ACTIONS> mean{},m2{},batch_mean{},batch_m2{};uint64_t samples=0;
  for(uint64_t group=0;group<groups;group++){
    std::array<double,TAIWANESE::ACTIONS> sum{};
    for(unsigned j=0;j<batch;j++){
      const auto deal=dealer.deal(rng);const auto matrix=TAIWANESE::payoff_matrix(TAIWANESE::evaluate(deal,game.rules()),game.rules());
      const auto q=TAIWANESE::frozen_policy(game,solver,deal.hands[1]);const auto physical=TAIWANESE::mixture_values(matrix,q,0);
      std::array<double,TAIWANESE::ACTIONS> raw{};for(int a=0;a<TAIWANESE::ACTIONS;a++)raw[canonical.canonical_action(a)]=physical[a];
      const auto projected=canonical.project_suit_invariant(raw);double value=0;
      for(int a=0;a<TAIWANESE::ACTIONS;a++)value+=own[a]*projected[canonical.canonical_action(a)];
      ++samples;
      for(int a=0;a<TAIWANESE::ACTIONS;a++){
        const double r=projected[canonical.canonical_action(a)]-value;sum[a]+=r;
        const double delta=r-mean[a];mean[a]+=delta/double(samples);m2[a]+=delta*(r-mean[a]);
      }
    }
    for(int a=0;a<TAIWANESE::ACTIONS;a++){
      const double r=sum[a]/batch,delta=r-batch_mean[a];batch_mean[a]+=delta/double(group+1);batch_m2[a]+=delta*(r-batch_mean[a]);
    }
  }
  double one=0,many=0,max_difference=0;
  for(int a=0;a<TAIWANESE::ACTIONS;a++){one+=m2[a]/double(samples-1)/TAIWANESE::ACTIONS;many+=batch_m2[a]/double(groups-1)/TAIWANESE::ACTIONS;max_difference=std::max(max_difference,std::abs(mean[a]-batch_mean[a]));}
  std::cout<<"Fixed hero and frozen policies; mean per-action regret-estimator variance\n"
           <<"canonical_id "<<canonical.index<<" groups "<<groups<<" batch_size "<<batch<<" samples "<<samples<<" seed "<<seed
           <<" single_variance "<<one<<" batch_variance "<<many<<" variance_ratio "<<(one>0?many/one:0)
           <<" expected_ratio "<<1.0/batch<<" mean_difference_max "<<max_difference<<"\n";
}

}
int main(int argc,char ** argv){try{
  const std::string command=argc>1?argv[1]:"help";
  if(command=="help"){
    std::cout<<"cfr_taiwanese_disk train iterations checkpoint.sqlite3 [--memory-mib 64] [--checkpoint-every 10000] [--seed 42] [--batch-size 1] [--seconds N] [--resume]\n"
             <<"cfr_taiwanese_disk query checkpoint.sqlite3 'seven cards' [deals=1000] [--memory-mib 64] [--csv sets.csv] [--policy average|current|updated-average]\n"
             <<"cfr_taiwanese_disk response checkpoint.sqlite3 hands selection holdout [--memory-mib 64] [--csv observations.csv] [--policy average|current|updated-average] [--eval-seed 123]\n"
             <<"cfr_taiwanese_disk variance checkpoint.sqlite3 'seven cards' groups [--batch-size 8] [--seed 42] [--memory-mib 64]\n"
             <<"cfr_taiwanese_disk verify checkpoint.sqlite3 [--memory-mib 64]\n"
             <<"Full 6,009,159-hand natural-card model, one training thread; unvisited rows are implicit zeros.\n"
             <<"Memory limit covers SQLite heap/cache; fixed engine/evaluator overhead is additional. No equilibrium is claimed.\n";return 0;
  }
  const bool train=command=="train",query=command=="query",response=command=="response",verify=command=="verify",var=command=="variance";
  if(!train&&!query&&!response&&!verify&&!var)throw std::invalid_argument("Unknown command");
  if(argc<(var?5:train||query?4:response?6:3))throw std::invalid_argument("Missing path/count/hand; see help");
  const std::filesystem::path path=train?argv[3]:argv[2];
  const int64_t iterations=train?number(argv[2],1):0;
  const auto hero=(query||var)?TAIWANESE::parse_hand(argv[3]):TAIWANESE::Hand{};
  uint64_t samples=1000,hands=0,selection=0,holdout=0,seed=42;size_t mib=64;int64_t checkpoint_every=10000,seconds=0;bool resume=false,seed_given=false,batch_given=false,checkpoint_given=false;unsigned batch=var?8:1;
  if(response){hands=uint64_t(number(argv[3],2));selection=uint64_t(number(argv[4],2));holdout=uint64_t(number(argv[5],2));}
  int options=var?5:train?4:query?4:response?6:3;
  if(var)samples=uint64_t(number(argv[4],2));
  if(query&&argc>options&&std::string(argv[options]).find("--")!=0)samples=uint64_t(number(argv[options++],2));
  std::string csv,policy_name="average";uint64_t evaluation_seed=123;
  auto policy_kind=TAIWANESE::disk::PolicyKind::Average;
  for(int i=options;i<argc;i++){
    const std::string flag=argv[i];if(flag=="--resume"&&train){resume=true;continue;}
    if(i+1>=argc)throw std::invalid_argument("Missing option value");const char * value=argv[++i];
    if(flag=="--memory-mib"){const auto n=number(value,8);if(n>1024)throw std::invalid_argument("Use 8..1024 MiB for SQLite");mib=size_t(n);}
    else if(flag=="--checkpoint-every"&&train){checkpoint_every=number(value,1);checkpoint_given=true;if(checkpoint_every>10000)throw std::invalid_argument("Checkpoint interval must be 1..10000 to bound WAL memory/disk growth");}
    else if(flag=="--seed"&&(train||var)){seed=uint64_t(number(value,1));seed_given=true;}
    else if(flag=="--seconds"&&train){seconds=number(value,1);if(seconds>86400)throw std::invalid_argument("Time budget must be 1..86400 seconds");}
    else if(flag=="--batch-size"&&(train||var)){const auto n=number(value,1);if(n>256)throw std::invalid_argument("Use conditional batch size 1..256");batch=unsigned(n);batch_given=true;}
    else if(flag=="--csv"&&(query||response))csv=value;
    else if(flag=="--eval-seed"&&response)evaluation_seed=uint64_t(number(value,1));
    else if(flag=="--policy"&&(query||response)){
      policy_name=value;
      if(policy_name=="average")policy_kind=TAIWANESE::disk::PolicyKind::Average;
      else if(policy_name=="current")policy_kind=TAIWANESE::disk::PolicyKind::Current;
      else if(policy_name=="updated-average")policy_kind=TAIWANESE::disk::PolicyKind::UpdatedAverage;
      else throw std::invalid_argument("Policy must be average, current or updated-average");
    }
    else throw std::invalid_argument("Unknown option: "+flag);
  }
  if(resume&&seed_given)throw std::invalid_argument("Resume restores the saved RNG; omit --seed");
  if(!csv.empty()&&std::filesystem::exists(csv))throw std::invalid_argument("CSV output exists; choose a new filename");
  TAIWANESE::SharedCanonicalGame game;
  const auto start=std::chrono::steady_clock::now();
  const auto mode=train?(resume?TAIWANESE::disk::Mode::Resume:TAIWANESE::disk::Mode::Create):TAIWANESE::disk::Mode::ReadOnly;
  std::cout<<std::setprecision(10)<<"Full-resolution disk-backed Taiwanese CFR; SQLite "<<sqlite3_libversion()<<"; NOT a solved equilibrium\n";
  std::cout<<"Opening checkpoint "<<path<<std::endl;
  if(mode==TAIWANESE::disk::Mode::Resume)
    std::cout<<"Validating all stored checkpoint rows before training; large checkpoints may take several minutes."<<std::endl;
  TAIWANESE::disk::CanonicalSolver solver(game,path,mode,mib*1024*1024,seed,0,train?batch:1);
  if(train&&resume&&batch_given)solver.set_batch_size(batch);
  if(train&&!checkpoint_given)checkpoint_every=std::max<int64_t>(1,10000/solver.state().batch_size);
  if(train){
    std::signal(SIGINT,stop_handler);std::signal(SIGTERM,stop_handler);
    int64_t remaining=iterations;
    const auto training_start=std::chrono::steady_clock::now();
    std::cout<<"initialization_seconds "<<std::chrono::duration<double>(training_start-start).count()<<std::endl;
    const auto deadline=seconds?training_start+std::chrono::seconds(seconds):std::chrono::steady_clock::time_point::max();
    while(remaining>0&&!stopped&&std::chrono::steady_clock::now()<deadline){
      const int64_t chunk=std::min(remaining,checkpoint_every-solver.iterations()%checkpoint_every);
      const int64_t completed=solver.iterate(chunk,[&]{return stopped!=0||std::chrono::steady_clock::now()>=deadline;});remaining-=completed;
      solver.checkpoint();report(solver);
      std::cout<<"elapsed_seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" training_seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-training_start).count()<<std::endl;
      if(completed==0)break;
    }
    if(stopped)std::cout<<"Stopped at a completed iteration; checkpoint saved.\n";
    else if(remaining>0)std::cout<<"Time budget reached; checkpoint saved.\n";
    return 0;
  }
  if(var){variance(game,solver,hero,samples,batch,seed);report(solver);return 0;}
  if(verify){solver.verify();std::cout<<"Complete stored-row and metadata verification passed.\n";report(solver);return 0;}
  std::cout<<"policy_view "<<policy_name<<std::endl;
  auto analyze=[&](const auto & frozen)->int{
  if(response){
    std::ofstream observations;
    if(!csv.empty()){observations.open(csv);if(!observations)throw std::runtime_error("Cannot create observations CSV");observations<<std::setprecision(17)<<"index,canonical_id,selected_action,response_ev,policy_ev,gain,policy_view,iterations,evaluation_seed,table_digest\n";}
    const auto r=TAIWANESE::evaluate_response(game,frozen,hands,selection,holdout,evaluation_seed,[&](const TAIWANESE::ResponseObservation & o){
      if(observations.is_open()){observations<<o.index<<","<<o.canonical_id<<","<<o.action<<","<<o.response_ev<<","<<o.policy_ev<<","<<o.gain<<","<<policy_name<<","<<solver.iterations()<<","<<evaluation_seed<<","<<solver.state().digest<<"\n";if(!observations)throw std::runtime_error("Cannot write observations CSV");}
    });
    if(observations.is_open()){observations.close();if(!observations)throw std::runtime_error("Cannot finish observations CSV");}
    std::cout<<"hands "<<hands<<" selection_deals "<<selection<<" holdout_deals "<<holdout<<" gain "<<r.gain<<" SE "<<r.standard_error<<" approximate_95_margin "<<1.96*r.standard_error<<" evaluation_seed "<<evaluation_seed<<"\n"
             <<"Independent learned-response gain lower-bounds exploitability; it is not an upper-bound certificate.\n";report(solver);return 0;
  }
  auto opponent=[&](const TAIWANESE::Hand & hand){return TAIWANESE::frozen_policy(game,frozen,hand);};
  const auto policy=opponent(hero);const auto values=TAIWANESE::estimate_set_values(hero,samples,91,game.rules(),opponent);
  const auto row=solver.raw_row(values.canonical_id);
  std::array<int,TAIWANESE::ACTIONS> order{};std::iota(order.begin(),order.end(),0);std::stable_sort(order.begin(),order.end(),[&](int a,int b){return values.mean[a]>values.mean[b];});
  std::cout<<"canonical_id "<<values.canonical_id<<" hand_updates "<<row.updates<<" averaging_updates "<<row.averaged<<" policy_source "<<(row.updates?policy_name:"uniform-unvisited")<<"\n"
           <<"Per-set Monte Carlo EVs and standard errors; selected maxima are not certified optimal sets.\n";
  for(int i=0;i<10;i++){const int a=order[i];std::cout<<a<<" | "<<TAIWANESE::set_text(hero,a)<<" | probability "<<policy[a]<<" EV "<<values.mean[a]<<" SE "<<values.standard_error[a]<<"\n";}
  if(!csv.empty()){
    std::ofstream out(csv);if(!out)throw std::runtime_error("Cannot create CSV");out<<std::setprecision(17)<<"action,set,probability,ev,standard_error,samples,canonical_id,iterations,hand_updates,averaging_updates,policy_view,table_digest\n";
    for(int a:order)out<<a<<",\""<<TAIWANESE::set_text(hero,a)<<"\","<<policy[a]<<","<<values.mean[a]<<","<<values.standard_error[a]<<","<<samples<<","<<values.canonical_id<<","<<solver.iterations()<<","<<row.updates<<","<<row.averaged<<","<<policy_name<<","<<solver.state().digest<<"\n";
    out.close();if(!out)throw std::runtime_error("Cannot finish CSV");
  }
  report(solver);return 0;
  };
  if(policy_kind==TAIWANESE::disk::PolicyKind::Average)return analyze(solver);
  const TAIWANESE::disk::PolicyView view(solver,policy_kind);return analyze(view);
}catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}}
