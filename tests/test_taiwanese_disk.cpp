#include <chrono>
#include <fstream>
#include <iostream>
#include "TaiwaneseDiskSolver.h"
namespace {
void check(bool ok,const char * message){if(!ok)throw std::runtime_error(message);}
struct Game {
  static constexpr bool shared_simultaneous_policy=true;
  struct State {std::array<size_t,2> type;};
  size_t rows=20000;int actions=3;
  std::string name() const{return "disk-reference-v1 rows="+std::to_string(rows)+" actions="+std::to_string(actions);}
  size_t num_infosets() const{return rows;}
  int max_actions() const{return actions;}
  State deal(std::mt19937_64 & rng) const{return {{rng()%rows,rng()%rows}};}
  State conditional_deal(const State & first,int player,std::mt19937_64 & rng) const{auto state=first;state.type[1-player]=rng()%rows;return state;}
  size_t simultaneous_infoset(const State & s,int player) const{return s.type[player];}
  void simultaneous_project(const State &,int,double *) const{}
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const{
    constexpr double matrix[3][3]={{0,2,-1},{-2,0,3},{1,-3,0}};
    for(int a=0;a<actions;a++){
      values[a]=0;
      for(int b=0;b<actions;b++)values[a]+=opponent[b]*(matrix[a%3][b%3]+(int(s.type[player]%5)-int(s.type[1-player]%5))*((a+b)%3-1)*0.25+0.01*(a-b));
    }
  }
};
struct FaultGame:Game {
  mutable int calls=0;bool fail=false;
  void simultaneous_values(const State & s,int player,const double * opponent,double * values) const{
    if(fail&&++calls==2)throw std::runtime_error("injected payoff failure");Game::simultaneous_values(s,player,opponent,values);
  }
};
std::vector<float> dense_tables(const std::filesystem::path & path){
  std::ifstream in(path,std::ios::binary);uint64_t hsize=0,entries=0;int64_t it=0,warm=0;
  in.read(reinterpret_cast<char *>(&hsize),8);in.seekg(std::streamoff(hsize),std::ios::cur);
  in.read(reinterpret_cast<char *>(&it),8);in.read(reinterpret_cast<char *>(&warm),8);in.read(reinterpret_cast<char *>(&entries),8);
  std::vector<float> out(2*entries);in.read(reinterpret_cast<char *>(out.data()),std::streamsize(out.size()*4));check(bool(in),"Read dense oracle");return out;
}
void equivalent(const std::filesystem::path & root,size_t rows,int actions,int64_t iterations,unsigned batch=1){
  Game game{rows,actions};MCCFR::Solver<Game> dense(game);dense.averaging_starts_at=5;
  if(batch==1)dense.iterate_full_mixture(iterations,1,77);else dense.iterate_conditional_mixture(iterations,batch,77);
  const std::string suffix=batch==1?"":"-batch"+std::to_string(batch);
  const auto baseline=root/("dense-"+std::to_string(rows)+suffix+".mccfr");dense.save(baseline.string());const auto expected=dense_tables(baseline);
  const auto path=root/("disk-"+std::to_string(rows)+suffix+".sqlite3");
  {
    TAIWANESE::disk::Solver<Game> disk(game,path,TAIWANESE::disk::Mode::Create,8*1024*1024,77,5,batch);
    disk.iterate(iterations/3);disk.checkpoint();disk.verify();
    check(disk.memory_highwater()<=8*1024*1024,"SQLite exceeded its hard heap limit");
  }
  {
    // Changing the cache size and splitting the run must not change a float or the RNG stream.
    TAIWANESE::disk::Solver<Game> disk(game,path,TAIWANESE::disk::Mode::Resume,16*1024*1024);
    disk.iterate(iterations-iterations/3);disk.checkpoint();disk.verify();
    check(disk.iterations()==iterations&&disk.state().updates==uint64_t(iterations)*2,"Disk iteration/update counts");
    check(disk.state().batch_size==batch&&disk.state().sampled_deals==uint64_t(iterations)*2*batch,"Conditional sampler metadata/resume counts");
    check(disk.state().averaged==uint64_t(iterations-5)*2,"Disk warm-up counts");
    for(size_t id=0;id<rows;id++){
      const auto row=disk.raw_row(id);
      for(int a=0;a<actions;a++){
        check(std::memcmp(&row.regret[a],&expected[id*actions+a],sizeof(float))==0,"Disk/dense regret bytes differ");
        check(std::memcmp(&row.sum[a],&expected[rows*actions+id*actions+a],sizeof(float))==0,"Disk/dense average bytes differ");
      }
      check(disk.average_strategy(id,actions)==dense.average_strategy(id,actions),"Disk/dense policy differs");
    }
  }
  {
    TAIWANESE::disk::Solver<Game> disk(game,path,TAIWANESE::disk::Mode::ReadOnly,8*1024*1024);disk.verify();
    check(disk.iterations()==iterations,"Read-only iteration count");bool rejected=false;
    try{TAIWANESE::disk::PolicyView view(disk,TAIWANESE::disk::PolicyKind::UpdatedAverage);(void)view;}catch(const std::invalid_argument &){rejected=true;}check(rejected,"Warm-up policy view accepted an invalid endpoint assumption");rejected=false;
    try{disk.iterate(1);}catch(const std::runtime_error &){rejected=true;}check(rejected,"Read-only training accepted");
  }
}
void corrupt(const std::filesystem::path & path,int what){
  sqlite3 * db=nullptr;check(sqlite3_open(path.c_str(),&db)==SQLITE_OK,"Open corruption fixture");
  const char * sql=what==1?"SELECT data FROM solver_state WHERE id=1":"SELECT data FROM policy_rows WHERE id=0";
  sqlite3_stmt * q=nullptr;check(sqlite3_prepare_v2(db,sql,-1,&q,nullptr)==SQLITE_OK&&sqlite3_step(q)==SQLITE_ROW,"Read corruption fixture");
  const auto * start=static_cast<const char *>(sqlite3_column_blob(q,0));std::vector<char> data(start,start+sqlite3_column_bytes(q,0));sqlite3_finalize(q);
  if(what==2)check(sqlite3_exec(db,"DELETE FROM policy_rows WHERE id=0",nullptr,nullptr,nullptr)==SQLITE_OK,"Delete fixture row");
  else{
    data[data.size()-1]^=1;const char * update=what==1?"UPDATE solver_state SET data=?1 WHERE id=1":"UPDATE policy_rows SET data=?1 WHERE id=0";
    check(sqlite3_prepare_v2(db,update,-1,&q,nullptr)==SQLITE_OK,"Prepare corruption");sqlite3_bind_blob(q,1,data.data(),int(data.size()),SQLITE_TRANSIENT);check(sqlite3_step(q)==SQLITE_DONE,"Write corruption");sqlite3_finalize(q);
  }
  sqlite3_close(db);
}
}
int main(){const auto root=std::filesystem::temp_directory_path()/("taiwanese-disk-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));std::filesystem::create_directory(root);
try{
  {
    using TAIWANESE::disk::PolicyKind;using TAIWANESE::disk::policy_strategy;TAIWANESE::disk::Row row{};std::array<double,3> p{};
    policy_strategy(row,3,PolicyKind::UpdatedAverage,p.data());for(double x:p)check(std::abs(x-1.0/3)<1e-12,"Unvisited policy view");
    row.regret[0]=3;row.regret[1]=1;row.regret[2]=-2;row.averaged=1;for(int a=0;a<3;a++)row.sum[a]=float(1.0/3);
    policy_strategy(row,3,PolicyKind::UpdatedAverage,p.data());check(std::abs(p[0]-.75)<1e-7&&std::abs(p[1]-.25)<1e-7&&p[2]<1e-7,"First-visit endpoint replacement");
    row.averaged=2;const std::array<double,3> middle{.6,.4,0};for(int a=0;a<3;a++)row.sum[a]=float(1.0/3+middle[a]);
    policy_strategy(row,3,PolicyKind::UpdatedAverage,p.data());check(std::abs(p[0]-.675)<1e-7&&std::abs(p[1]-.325)<1e-7&&p[2]<1e-7,"Updated-average versus explicit policy sequence");
    policy_strategy(row,3,PolicyKind::Current,p.data());check(p[0]==.75&&p[1]==.25&&p[2]==0,"Current strategy view");
  }
  equivalent(root,20000,3,20000); // Database larger than the 8 MiB budget: exercises cache spilling.
  equivalent(root,3,105,2000);   // Full action buffer, frequent same-row collisions, action 104.
  equivalent(root,257,3,600,1);equivalent(root,257,3,600,8);equivalent(root,3,105,200,4);
  std::vector<uint64_t> hero_visits;
  {Game same{257,3};TAIWANESE::disk::Solver<Game> base(same,root/"disk-257.sqlite3",TAIWANESE::disk::Mode::ReadOnly,8*1024*1024);for(size_t row=0;row<257;row++)hero_visits.push_back(base.raw_row(row).updates);}
  {Game same{257,3};TAIWANESE::disk::Solver<Game> batched(same,root/"disk-257-batch8.sqlite3",TAIWANESE::disk::Mode::ReadOnly,8*1024*1024);for(size_t row=0;row<257;row++)check(batched.raw_row(row).updates==hero_visits[row],"Batch size changed the hero-deal stream");}
  FaultGame fault;fault.rows=7;const auto path=root/"rollback.sqlite3";uint64_t committed=0;
  {
    TAIWANESE::disk::Solver<FaultGame> disk(fault,path,TAIWANESE::disk::Mode::Create,8*1024*1024);
    disk.iterate(20);disk.checkpoint();committed=disk.state().digest;
    fault.fail=true;fault.calls=0;bool rejected=false;
    try{disk.iterate(1);}catch(const std::runtime_error &){rejected=true;}check(rejected,"Fault injection did not run");
    rejected=false;try{disk.checkpoint();}catch(const std::runtime_error &){rejected=true;}check(rejected,"Partial iteration was checkpointed");
  }
  fault.fail=false;
  {
    TAIWANESE::disk::Solver<FaultGame> disk(fault,path,TAIWANESE::disk::Mode::Resume,8*1024*1024);disk.verify();
    check(disk.iterations()==20&&disk.state().digest==committed,"Failed transaction altered committed policy");
  }
  Game game{3,105};const auto clean=root/"disk-3.sqlite3";
  for(int what=0;what<3;what++){
    const auto bad=root/("corrupt-"+std::to_string(what)+".sqlite3");std::filesystem::copy_file(clean,bad);corrupt(bad,what);bool rejected=false;
    try{TAIWANESE::disk::Solver<Game> broken(game,bad,TAIWANESE::disk::Mode::Resume,8*1024*1024);}catch(const std::runtime_error &){rejected=true;}
    check(rejected&&std::filesystem::exists(bad),"Corrupt checkpoint accepted or deleted");
  }
  const auto automatic=root/"automatic.sqlite3";Game auto_game{5,3};
  {TAIWANESE::disk::Solver<Game> disk(auto_game,automatic,TAIWANESE::disk::Mode::Create,8*1024*1024);disk.iterate(10001);}
  {TAIWANESE::disk::Solver<Game> disk(auto_game,automatic,TAIWANESE::disk::Mode::Resume,8*1024*1024);check(disk.iterations()==10000,"Automatic bounded transaction checkpoint missing");disk.verify();}
  bool rejected=false;try{TAIWANESE::disk::Solver<Game> tiny(game,root/"denied.sqlite3",TAIWANESE::disk::Mode::Create,1024);}catch(const std::invalid_argument &){rejected=true;}
  check(rejected&&!std::filesystem::exists(root/"denied.sqlite3"),"Invalid budget touched the checkpoint");
  {
    TAIWANESE::disk::Solver<Game> read(game,clean,TAIWANESE::disk::Mode::ReadOnly,8*1024*1024);rejected=false;
    try{TAIWANESE::disk::Solver<Game> second(game,root/"second.sqlite3",TAIWANESE::disk::Mode::Create,8*1024*1024);}catch(const std::runtime_error &){rejected=true;}
    check(rejected&&!std::filesystem::exists(root/"second.sqlite3"),"Second process-global budget owner accepted");
  }
  std::filesystem::remove_all(root);std::cout<<"Disk CFR tests passed: bit-identical dense/resumed floats, 105 actions, cache spill, rollback and corruption checks\n";return 0;
}catch(const std::exception & e){std::filesystem::remove_all(root);std::cerr<<e.what()<<"\n";return 1;}}
