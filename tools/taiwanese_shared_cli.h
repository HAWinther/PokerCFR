#ifndef POKERCFR_TAIWANESE_SHARED_CLI_H
#define POKERCFR_TAIWANESE_SHARED_CLI_H
#include "TaiwaneseSharedGame.h"

namespace {
int shared_cli(int argc,char ** argv){
  const std::string command=argv[1];
  const bool train=command=="train-shared",query=command=="query-shared";
  if(argc<(query?5:train?4:6))throw std::invalid_argument("Supply the checkpoint and required counts/hand; see help");
  size_t rows=4096,memory_mib=64;uint32_t first=0;uint64_t seed=42;int threads=1;bool resume=false;
  std::string csv;
  const int options=train?4:query?5:6;
  for(int i=options;i<argc;i++){
    const std::string option=argv[i];
    if(option=="--resume"&&train){resume=true;continue;}
    if(i+1>=argc)throw std::invalid_argument("Missing shared option value");
    const char * value=argv[++i];
    if(option=="--rows"){const auto n=number(value,1);if(n>TAIWANESE::HandIndexer::HANDS)throw std::invalid_argument("Too many hand rows");rows=size_t(n);}
    else if(option=="--first-id"){const auto n=number(value,0);if(n>=TAIWANESE::HandIndexer::HANDS)throw std::invalid_argument("Invalid first hand ID");first=uint32_t(n);}
    else if(option=="--memory-mib"){const auto n=number(value,1);if(uint64_t(n)>std::numeric_limits<size_t>::max()/(1024*1024))throw std::invalid_argument("Memory budget overflow");memory_mib=size_t(n);}
    else if(option=="--seed"&&train)seed=uint64_t(number(value,1));
    else if(option=="--threads"&&train){const auto n=number(value,1);if(n>64)throw std::invalid_argument("Use 1..64 threads");threads=int(n);}
    else if(option=="--csv"&&query)csv=value;
    else throw std::invalid_argument("Unknown shared option: "+option);
  }
  // Validate requested work before allocating memory or touching an existing checkpoint.
  const int64_t iterations=train?number(argv[2],1):0;
  const uint64_t samples=query?uint64_t(number(argv[4],2)):0;
  const uint64_t hands=(!train&&!query)?uint64_t(number(argv[3],2)):0;
  const uint64_t selection=(!train&&!query)?uint64_t(number(argv[4],2)):0;
  const uint64_t holdout=(!train&&!query)?uint64_t(number(argv[5],2)):0;
  const auto hero=query?TAIWANESE::parse_hand(argv[3]):TAIWANESE::Hand{};
  const std::filesystem::path checkpoint=train?argv[3]:argv[2];
  if(train&&!resume&&std::filesystem::exists(checkpoint))throw std::invalid_argument("Checkpoint exists; use --resume or a new filename");
  const auto allocation_start=std::chrono::steady_clock::now();
  TAIWANESE::SharedCanonicalGame game(rows,first);
  TAIWANESE::SharedCanonicalSolver solver(game,memory_mib*1024*1024);
  const double allocation_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-allocation_start).count();
  if(!train||resume)solver.load(checkpoint.string());
  std::cout<<std::setprecision(10)<<"Shared exact-hand policy; "<<(game.full_resolution()?"all canonical hands allocated":"validation window; uniform outside")<<"; NOT a solved equilibrium\n"
           <<"first_id "<<first<<" rows "<<rows<<" strategy_table_bytes "<<solver.table_bytes()<<" allocation_seconds "<<allocation_seconds<<"\n";
  if(train){
    const auto start=std::chrono::steady_clock::now();solver.iterate_full_mixture(iterations,threads,seed);
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    const auto temporary=checkpoint.string()+".tmp."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto save_start=std::chrono::steady_clock::now();
    try{solver.save(temporary,true);std::filesystem::rename(temporary,checkpoint);}catch(...){std::filesystem::remove(temporary);throw;}
    const double save_seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-save_start).count();
    std::array<uint64_t,5> histogram{};std::array<uint64_t,25> visited_orbits{},allocated_orbits{};double averaged=0;
    for(size_t row=0;row<rows;row++){
      const double visits=solver.visits(row);averaged+=visits;
      ++histogram[visits==0?0:visits<1.5?1:visits<9.5?2:visits<99.5?3:4];
      const auto orbit=TAIWANESE::HandIndexer::orbit_size(TAIWANESE::HandIndexer::instance().unrank(first+uint32_t(row)));
      ++allocated_orbits[orbit];if(visits>0)++visited_orbits[orbit];
    }
    std::cout<<"iterations "<<solver.iterations()<<" seed "<<seed<<" threads "<<threads<<" training_seconds "<<seconds<<" checkpoint_seconds "<<save_seconds
             <<" averaged_hand_updates "<<averaged<<" visited_rows "<<rows-histogram[0]<<"/"<<rows
             <<" visits_0 "<<histogram[0]<<" visits_1 "<<histogram[1]<<" visits_2_9 "<<histogram[2]<<" visits_10_99 "<<histogram[3]<<" visits_100_plus "<<histogram[4]<<"\n";
    for(size_t orbit=1;orbit<allocated_orbits.size();orbit++)if(allocated_orbits[orbit])
      std::cout<<"suit_orbit "<<orbit<<" allocated_rows "<<allocated_orbits[orbit]<<" visited_rows "<<visited_orbits[orbit]<<"\n";
    return 0;
  }
  if(!query){
    const auto report=TAIWANESE::evaluate_response(game,solver,hands,selection,holdout);
    std::cout<<"hands "<<hands<<" selection_deals "<<selection<<" holdout_deals "<<holdout<<" gain "<<report.gain<<" SE "<<report.standard_error<<" approximate_95_margin "<<1.96*report.standard_error<<"\n"
             <<"Learned-response gain lower-bounds exploitability; it is not an upper-bound certificate.\n";return 0;
  }
  auto opponent=[&](const TAIWANESE::Hand & hand){return TAIWANESE::frozen_policy(game,solver,hand);};
  const auto policy=opponent(hero);const auto values=TAIWANESE::estimate_set_values(hero,samples,91,game.rules(),opponent);
  std::array<int,TAIWANESE::ACTIONS> order{};std::iota(order.begin(),order.end(),0);
  std::stable_sort(order.begin(),order.end(),[&](int a,int b){return values.mean[a]>values.mean[b];});
  const size_t hero_row=game.row(values.canonical_id);const bool tracked=hero_row!=TAIWANESE::SharedCanonicalSolver::inactive_infoset;
  const double updates=tracked?solver.visits(hero_row):0;
  const std::string source=!tracked?"uniform-outside-window":updates==0?"uniform-unvisited":"learned-average";
  std::cout<<"canonical_id "<<values.canonical_id<<" tracked "<<tracked<<" averaging_hand_updates "<<updates<<" policy_source "<<source<<"\n";
  for(int i=0;i<10;i++){const int a=order[i];std::cout<<a<<" | "<<TAIWANESE::set_text(hero,a)<<" | probability "<<policy[a]<<" EV "<<values.mean[a]<<" SE "<<values.standard_error[a]<<"\n";}
  if(!csv.empty()){
    std::ofstream file(csv);if(!file)throw std::runtime_error("Cannot create query CSV");
    file<<std::setprecision(17)<<"action,set,probability,ev,standard_error,samples,canonical_id,iterations,first_id,rows,averaging_hand_updates,policy_source\n";
    for(int a:order)file<<a<<",\""<<TAIWANESE::set_text(hero,a)<<"\","<<policy[a]<<","<<values.mean[a]<<","<<values.standard_error[a]<<","<<samples<<","<<values.canonical_id<<","<<solver.iterations()<<","<<first<<","<<rows<<","<<updates<<","<<source<<"\n";
    file.close();if(!file)throw std::runtime_error("Cannot finish query CSV");
  }
  return 0;
}
}
#endif
