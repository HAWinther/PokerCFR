#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <filesystem>
#include <mutex>
#include "TaiwaneseMCCFR.h"
#include "TaiwaneseIndex.h"
#include "TaiwaneseBaseline.h"
#include "TaiwaneseCanonicalGame.h"
#include "MCCFR.h"

namespace {
int64_t number(const char * text,int64_t minimum){
  size_t consumed=0;const std::string value=text;const auto n=std::stoll(value,&consumed);
  if(consumed!=value.size()||n<minimum)throw std::invalid_argument("Invalid numeric option: "+value);return n;
}
void stress(uint64_t count,int threads,const TAIWANESE::Rules & rules){
  if(threads<1||threads>64)throw std::invalid_argument("Use 1..64 stress threads");
  std::mt19937_64 warm_rng(42);(void)TAIWANESE::evaluate(TAIWANESE::random_deal(warm_rng),rules);
  std::atomic<uint64_t> completed{0};std::mutex output;std::vector<std::thread> workers;
  std::vector<std::exception_ptr> errors(threads);std::vector<int64_t> checksums(threads);std::vector<uint64_t> matrix_checks(threads);
  const auto start=std::chrono::steady_clock::now();
  for(int t=0;t<threads;t++)workers.emplace_back([&,t]{try{
    std::mt19937_64 rng(42+uint64_t(t)*0x9E3779B97F4A7C15ULL);uint64_t batch=0;
    const uint64_t local=count/uint64_t(threads)+(uint64_t(t)<count%uint64_t(threads));
    for(uint64_t k=0;k<local;k++){
      const auto deal=TAIWANESE::random_deal(rng);const auto parts=TAIWANESE::evaluate(deal,rules);
      const int a=std::uniform_int_distribution<int>(0,104)(rng),b=std::uniform_int_distribution<int>(0,104)(rng);
      const int fast=TAIWANESE::payoff(parts,a,b,rules),reference=TAIWANESE::reference_payoff(deal,a,b,rules);
      if(fast!=reference)throw std::runtime_error("Chosen-pair mismatch worker="+std::to_string(t)+" deal="+std::to_string(k));
      if(k%1024==0){const auto matrix=TAIWANESE::payoff_matrix(parts,rules);if(matrix[a*105+b]!=reference)throw std::runtime_error("Matrix mismatch");++matrix_checks[t];}
      checksums[t]+=fast;
      if(++batch==10000){const auto previous=completed.fetch_add(batch);if(previous/500000!=(previous+batch)/500000){std::lock_guard<std::mutex> lock(output);std::cerr<<"stress progress "<<previous+batch<<"/"<<count<<"\n";}batch=0;}
    }
    completed.fetch_add(batch);
  }catch(...){errors[t]=std::current_exception();}});
  for(auto & worker:workers)worker.join();for(auto error:errors)if(error)std::rethrow_exception(error);
  if(completed!=count)throw std::runtime_error("Stress count mismatch");
  std::cout<<"stress deals "<<count<<" threads "<<threads<<" chosen_pair_oracle "<<completed<<" sampled_matrix_cells "<<std::accumulate(matrix_checks.begin(),matrix_checks.end(),uint64_t(0))<<" seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" checksum "<<std::accumulate(checksums.begin(),checksums.end(),int64_t(0))<<"\n";
}
}
#include "taiwanese_shared_cli.h"
int main(int argc,char ** argv) {
  try {
    const std::string command=argc>1?argv[1]:"help";
    if(command=="help"){
      std::cout<<"cfr_taiwanese train-shared iterations checkpoint [--rows 4096] [--first-id 0] [--memory-mib 64] [--seed 42] [--threads 1] [--resume]\n"
               <<"cfr_taiwanese query-shared checkpoint \"seven cards\" deals [--rows 4096] [--first-id 0] [--memory-mib 64] [--csv sets.csv]\n"
               <<"cfr_taiwanese response-shared checkpoint hands selection holdout [--rows 4096] [--first-id 0] [--memory-mib 64]\n"
               <<"cfr_taiwanese stress [deals=10000000] [--threads 4]\n"
               <<"cfr_taiwanese train [iterations=10000] [checkpoint] [buckets=256] [--resume] [--dense] [--full-mixture] [--seed 42]\n"
               <<"cfr_taiwanese query checkpoint \"seven cards\" [deals=1000] [buckets=256] [sets.csv]\n"
               <<"cfr_taiwanese response checkpoint [hands=100] [selection=100] [holdout=200] [buckets=256]\n"
               <<"cfr_taiwanese baseline \"As Ah Kd Qc Js Th 9d\" [deals=10000] [sets.csv]\n"
               <<"cfr_taiwanese index-check [hands=6009159]\n"
               <<"cfr_taiwanese check [deals=1000]\n"
               <<"cfr_taiwanese benchmark [deals=10000] [--boards 1|2] [--weights 1,2,3] [--scoop 8]\n"
               <<"cfr_taiwanese toy [iterations=200000] [normal-form.csv] [--full-mixture]\n"
               <<"Finite-game solver and uniform-set baseline are not standard-deck GTO solutions.\n";return 0;
    }
    if(command=="train-shared"||command=="query-shared"||command=="response-shared")return shared_cli(argc,argv);
    if(command=="train"){
      const int64_t iterations=argc>2?number(argv[2],1):10000;const size_t buckets=argc>4?size_t(number(argv[4],1)):256;
      if(iterations<1)throw std::invalid_argument("Training iterations must be positive");
      bool resume=false,dense=false,full_mixture=false;uint64_t seed=42;
      for(int i=5;i<argc;i++){const std::string flag=argv[i];if(flag=="--resume")resume=true;else if(flag=="--dense")dense=true;else if(flag=="--full-mixture")full_mixture=true;else if(flag=="--seed"){if(i+1>=argc)throw std::invalid_argument("Missing seed value");seed=uint64_t(number(argv[++i],1));}else throw std::invalid_argument("Unknown training option");}
      TAIWANESE::CanonicalGame game(buckets,{},dense);TAIWANESE::CanonicalSolver solver(game);
      if(resume){if(argc<4)throw std::invalid_argument("Resume needs a checkpoint");solver.load(argv[3]);}
      else if(argc>3&&std::filesystem::exists(argv[3]))throw std::invalid_argument("Checkpoint exists; use --resume or a new filename");
      const auto start=std::chrono::steady_clock::now();if(full_mixture)solver.iterate_full_mixture(iterations,1,seed);else solver.iterate(iterations,1,seed);
      if(argc>3){
        const std::filesystem::path destination=argv[3];
        const auto temporary=destination.string()+".tmp."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        try{solver.save(temporary);std::filesystem::rename(temporary,destination);}catch(...){std::filesystem::remove(temporary);throw;}
      }
      std::cout<<"Bounded canonical-index modulo abstraction; NOT full-game GTO\niterations "<<solver.iterations()<<" buckets "<<buckets<<" seed "<<seed<<" threads 1 update "<<(full_mixture?"full-mixture":"external-sampling")<<" scoring "<<(dense?"dense-cache":full_mixture?"matrix-on-demand":"sampled-on-demand")<<" seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<"\n";
      std::vector<double> visits;size_t reached=0;
      for(size_t i=0;i<game.num_infosets();i++){
        // Undo player 1's constant traversal multiplicity; these are averaging-deal counts.
        const double count=solver.visits(i)/(i<buckets?1:TAIWANESE::ACTIONS);
        visits.push_back(count);reached+=count>0;
      }
      std::sort(visits.begin(),visits.end());
      std::cout<<"strategy_table_bytes "<<2*game.num_infosets()*TAIWANESE::ACTIONS*sizeof(std::atomic<float>)
               <<" averaged_infosets "<<reached<<"/"<<game.num_infosets()<<" averaging_deals_min "<<visits.front()
               <<" median "<<visits[visits.size()/2]<<" p95 "<<visits[(visits.size()-1)*95/100]<<" max "<<visits.back()<<"\n";return 0;
    }
    if(command=="query"||command=="response"){
      if(argc<3)throw std::invalid_argument("Supply a checkpoint path");
      const size_t buckets=command=="query"?(argc>5?uint64_t(number(argv[5],1)):256):(argc>6?uint64_t(number(argv[6],1)):256);
      TAIWANESE::CanonicalGame game(buckets);TAIWANESE::CanonicalSolver solver(game);solver.load(argv[2]);
      std::cout<<std::setprecision(10);
      if(command=="response"){
        const uint64_t hands=argc>3?uint64_t(number(argv[3],2)):100,selection=argc>4?uint64_t(number(argv[4],2)):100,holdout=argc>5?uint64_t(number(argv[5],2)):200;
        const auto report=TAIWANESE::evaluate_response(game,solver,hands,selection,holdout);
        std::cout<<"Learned response vs frozen seat-averaged policy; NOT an exploitability certificate\n"
                 <<"hands "<<hands<<" selection_deals "<<selection<<" holdout_deals "<<holdout<<" gain "<<report.gain<<" SE "<<report.standard_error<<" approximate_95_margin "<<1.96*report.standard_error<<"\n"
                 <<"Positive response gain lower-bounds exploitability; a small gain does not upper-bound it.\n";return 0;
      }
      if(argc<4)throw std::invalid_argument("Supply seven quoted cards");const auto hero=TAIWANESE::parse_hand(argv[3]);const int64_t samples=argc>4?number(argv[4],2):1000;
      if(samples<2)throw std::invalid_argument("Query needs at least two deals");
      auto opponent=[&](const TAIWANESE::Hand & hand){return TAIWANESE::frozen_policy(game,solver,hand);};
      const auto policy=opponent(hero);const auto values=TAIWANESE::estimate_set_values(hero,uint64_t(samples),91,game.rules(),opponent);
      std::array<int,TAIWANESE::ACTIONS> order{};std::iota(order.begin(),order.end(),0);std::stable_sort(order.begin(),order.end(),[&](int a,int b){return values.mean[a]>values.mean[b];});
      std::cout<<"Frozen symmetric abstract policy; NOT full-game GTO. Per-action EV estimates, not a certified optimal set.\n";
      for(int i=0;i<10;i++){const int a=order[i];std::cout<<a<<" | "<<TAIWANESE::set_text(hero,a)<<" | probability "<<policy[a]<<" EV "<<values.mean[a]<<" SE "<<values.standard_error[a]<<"\n";}
      if(argc>6){
        std::ofstream file(argv[6]);if(!file)throw std::runtime_error("Cannot create query export");
        file<<std::setprecision(17)<<"action,set,probability,ev,standard_error,samples,canonical_id,iterations,buckets\n";
        for(int a:order)file<<a<<",\""<<TAIWANESE::set_text(hero,a)<<"\","<<policy[a]<<","<<values.mean[a]<<","<<values.standard_error[a]<<","<<samples<<","<<values.canonical_id<<","<<solver.iterations()<<","<<buckets<<"\n";
      }
      return 0;
    }
    if(command=="baseline"){
      if(argc<3)throw std::invalid_argument("Supply seven quoted cards");
      const auto hand=TAIWANESE::parse_hand(argv[2]);const auto samples=argc>3?number(argv[3],2):10000;
      if(samples<2)throw std::invalid_argument("Baseline needs at least two deals");
      const auto result=TAIWANESE::uniform_set_baseline(hand,uint64_t(samples));
      std::array<int,TAIWANESE::ACTIONS> order{};std::iota(order.begin(),order.end(),0);
      std::stable_sort(order.begin(),order.end(),[&](int a,int b){return result.mean[a]>result.mean[b];});
      std::cout<<std::setprecision(10)<<"Uniform-random opponent-set baseline; NOT GTO\ncanonical_id "<<result.canonical_id<<" samples "<<samples<<"\n";
      std::cout<<"Action EVs are Monte Carlo estimates. Selecting the largest estimate is optimistic; SEs are per fixed action.\n";
      for(int i=0;i<10;i++){const int a=order[i];std::cout<<a<<" | "<<TAIWANESE::set_text(hand,a)<<" | EV "<<result.mean[a]<<" SE "<<result.standard_error[a]<<"\n";}
      if(argc>4){std::ofstream file(argv[4]);if(!file)throw std::runtime_error("Cannot create EV export");file<<std::setprecision(17)<<"action,set,ev,standard_error,samples,canonical_id\n";
        for(int a:order)file<<a<<",\""<<TAIWANESE::set_text(hand,a)<<"\","<<result.mean[a]<<","<<result.standard_error[a]<<","<<samples<<","<<result.canonical_id<<"\n";
      }
      return 0;
    }
    const int64_t count=argc>2?number(argv[2],1):command=="stress"?10000000:command=="index-check"?TAIWANESE::HandIndexer::HANDS:command=="toy"?200000:command=="benchmark"?10000:1000;
    if(count<=0)throw std::invalid_argument("Count must be positive");
    std::cout<<std::setprecision(10);
    if(command=="index-check"){
      const auto & index=TAIWANESE::HandIndexer::instance();
      if(count>index.size())throw std::invalid_argument("Too many hand IDs");
      uint64_t physical=0;const auto start=std::chrono::steady_clock::now();
      for(uint32_t id=0;id<uint32_t(count);id++){
        const auto masks=index.unrank(id);if(index.rank(masks)!=id)throw std::runtime_error("Index round-trip mismatch");
        physical+=TAIWANESE::HandIndexer::orbit_size(masks);
      }
      if(count==index.size()&&physical!=TAIWANESE::HandIndexer::PHYSICAL_HANDS)throw std::runtime_error("Physical orbit-weight mismatch");
      if(TAIWANESE::HandIndexer::burnside_count()!=index.size())throw std::runtime_error("Burnside count mismatch");
      std::cout<<"index-check hands "<<count<<" physical_orbit_sum "<<physical<<" seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<"\n";return 0;
    }
    if(command=="toy"){
      auto game=TAIWANESE::toy_game();MCCFR::Solver<TAIWANESE::FiniteGame> solver(game);
      bool full_mixture=false;
      if(argc>4){if(argc!=5||std::string(argv[4])!="--full-mixture")throw std::invalid_argument("Unknown toy option");full_mixture=true;}
      if(full_mixture)solver.iterate_full_mixture(count,1,42);else solver.iterate(count,1,42);
      const auto r=TAIWANESE::exact_report(game,solver);
      std::cout<<"Restricted 2-type / 3-action Taiwanese reference game; "<<count<<" iterations, "<<(full_mixture?"full-mixture":"external-sampling")<<"\n"
               <<"value "<<r.value<<" br0 "<<r.br0<<" br1 "<<r.br1<<" exact_exploitability "<<r.exploitability<<"\n";
      if(argc>3){
        std::ofstream file(argv[3]);if(!file)throw std::runtime_error("Cannot create normal-form output");
        // Nine pure policies per seat: one of three sets for each of two private types.
        for(int a=0;a<9;a++){for(int b=0;b<9;b++){
          double v=0;const int pa[2]={a%3,a/3},pb[2]={b%3,b/3};
          for(size_t k=0;k<game.samples().size();k++){auto t=game.samples()[k].type;v+=game.payoff_at(k,pa[t[0]],pb[t[1]])/double(game.samples().size());}
          file<<(b?",":"")<<v;
        }file<<"\n";}
      }
      return r.exploitability<0.05?0:2;
    }
    if(command!="check"&&command!="benchmark"&&command!="stress")throw std::invalid_argument("Unknown command");
    std::mt19937_64 rng(42);TAIWANESE::Rules rules;int threads=1;
    for(int i=3;i<argc;i++){
      const std::string option=argv[i];
      if(i+1>=argc)throw std::invalid_argument("Missing rule option value");
      const std::string value=argv[++i];
      if(option=="--threads"&&command=="stress"){const auto n=number(value.c_str(),1);if(n>64)throw std::invalid_argument("Use 1..64 stress threads");threads=int(n);}
      else if(option=="--boards"){const auto n=number(value.c_str(),1);if(n>2)throw std::invalid_argument("Use one or two boards");rules.boards=int(n);}
      else if(option=="--scoop"){const auto n=number(value.c_str(),0);if(n>1000)throw std::invalid_argument("Scoop too large");rules.scoop=int(n);}
      else if(option=="--weights"){
        std::string text=value;std::replace(text.begin(),text.end(),',',' ');std::istringstream stream(text);std::string extra;
        if(!(stream>>rules.weights[0]>>rules.weights[1]>>rules.weights[2])||(stream>>extra))throw std::invalid_argument("Expected three row weights");
      }else throw std::invalid_argument("Unknown rule option");
    }
    rules.validate();
    if(command=="stress"){stress(uint64_t(count),threads,rules);return 0;}
    // Warm up PokerLibrary's one-time rank tables outside measured sections.
    auto warm=TAIWANESE::random_deal(rng);(void)TAIWANESE::evaluate(warm,rules);
    double eval_seconds=0,matrix_seconds=0;int64_t checksum=0;
    for(int64_t k=0;k<count;k++){
      auto deal=TAIWANESE::random_deal(rng);const auto start=std::chrono::steady_clock::now();
      const auto parts=TAIWANESE::evaluate(deal,rules);const auto middle=std::chrono::steady_clock::now();
      const auto matrix=TAIWANESE::payoff_matrix(parts,rules);const auto end=std::chrono::steady_clock::now();
      eval_seconds+=std::chrono::duration<double>(middle-start).count();matrix_seconds+=std::chrono::duration<double>(end-middle).count();
      for(auto v:matrix){if(std::abs(int(v))>rules.bound())throw std::runtime_error("Payoff outside bounds");checksum+=v;}
      if(command=="check"){
        const auto reference=TAIWANESE::evaluate(deal,rules,true);
        for(int p=0;p<2;p++)for(int b=0;b<2;b++){
          if(parts[p][b].top!=reference[p][b].top||parts[p][b].middle!=reference[p][b].middle||parts[p][b].bottom!=reference[p][b].bottom)throw std::runtime_error("Reference evaluator mismatch");
        }
        const auto expected=TAIWANESE::payoff_matrix_reference(reference,rules);
        if(matrix!=expected)throw std::runtime_error("Reference matrix mismatch");
      }
    }
    std::cout<<command<<" deals "<<count<<" parts_us "<<eval_seconds*1e6/count<<" matrix_us "<<matrix_seconds*1e6/count<<" total_us "<<(eval_seconds+matrix_seconds)*1e6/count<<" checksum "<<checksum<<"\n";
    return 0;
  } catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}
}
