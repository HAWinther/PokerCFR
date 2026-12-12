#include <chrono>
#include <iostream>
#include <sys/resource.h>
#ifdef FAST_LOAD
#define CFR_RESIDENT_SQLITE_IMPORT 1
#endif
#include "TaiwaneseResidentSolver.h"
int main(int argc,char **argv){try{
 const size_t rows=262144;TAIWANESE::SharedCanonicalGame game(rows);
 const std::filesystem::path root=argv[2];const std::string command=argv[1];
 const auto start=std::chrono::steady_clock::now();
 if(command=="create"){
  TAIWANESE::disk::State initial;initial.game=game.name();initial.rows=rows;initial.actions=TAIWANESE::ACTIONS;
  std::mt19937_64 rng(MCCFR::detail::sampler_seed(42,0));std::ostringstream text;text<<rng;initial.rng=text.str();
  {
   TAIWANESE::disk::Store store(root/"synthetic.sqlite3",TAIWANESE::disk::Mode::Create,64*1024*1024,initial);
   for(size_t pair=0;pair<rows;pair+=2){++store.state.iterations;
    for(size_t j=0;j<2;j++){
     const size_t id=((pair+j)*104729)%rows;TAIWANESE::disk::Row row;row.updates=row.averaged=1;
     for(int a=0;a<TAIWANESE::ACTIONS;a++){row.regret[a]=float(int((id+a)%7)-3);row.sum[a]=1.0f/TAIWANESE::ACTIONS;}
     store.update(id,{},row);
    }
    store.state.sampled_deals+=2;if(store.state.updates%20000==0)store.commit();
   }
   store.commit();
  }
  TAIWANESE::resident::CanonicalSolver loaded(game,root/"synthetic.sqlite3",512*1024*1024,true);
  loaded.save(root/"synthetic.twres");
 }else{
  const bool sqlite=command=="sqlite";
#ifdef FAST_LOAD
  TAIWANESE::resident::LoadOptions options;options.threads=argc>3?unsigned(std::stoul(argv[3])):0;
  if(argc>4)options.sqlite_snapshot=std::string(argv[4])!="stream";
  TAIWANESE::resident::CanonicalSolver loaded(game,root/(sqlite?"synthetic.sqlite3":"synthetic.twres"),512*1024*1024,sqlite,options);
#else
  TAIWANESE::resident::CanonicalSolver loaded(game,root/(sqlite?"synthetic.sqlite3":"synthetic.twres"),512*1024*1024,sqlite);
#endif
  std::cout<<"digest "<<loaded.state().digest<<" updates "<<loaded.state().updates<<" ";
 }
 struct rusage usage{};getrusage(RUSAGE_SELF,&usage);
 std::cout<<"seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" maxrss_raw "<<usage.ru_maxrss<<"\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}}
