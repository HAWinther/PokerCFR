#ifndef POKERCFR_TAIWANESE_DISK_SOLVER_H
#define POKERCFR_TAIWANESE_DISK_SOLVER_H
#include "TaiwaneseCheckpoint.h"
#include <sqlite3.h>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <type_traits>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace TAIWANESE::disk {
// SQLite's heap limit is process-global. This API deliberately permits one bounded store per process.
// The standalone tool does not configure a custom allocator/page cache, and disables memory mapping.
class HeapBudget {
  static inline std::atomic_flag active=ATOMIC_FLAG_INIT;
  sqlite3_int64 previous=0,previous_soft=0;bool changed=false;
public:
  explicit HeapBudget(size_t bytes,bool resident_snapshot=false){
    if(bytes<8*1024*1024||bytes>size_t(resident_snapshot?65536:1024)*1024*1024)throw std::invalid_argument(resident_snapshot?"Use a resident SQLite snapshot budget of 8..65536 MiB":"Use a SQLite memory budget of 8..1024 MiB");
    if(active.test_and_set())throw std::runtime_error("Only one bounded SQLite store may be open per process");
    try{
      if(sqlite3_libversion_number()<3031000||sqlite3_initialize()!=SQLITE_OK)throw std::runtime_error("SQLite >=3.31 is required");
      previous_soft=sqlite3_soft_heap_limit64(-1);
      previous=sqlite3_hard_heap_limit64(sqlite3_int64(bytes));changed=true;
      sqlite3_soft_heap_limit64(sqlite3_int64(bytes));
      if(sqlite3_hard_heap_limit64(-1)!=sqlite3_int64(bytes))throw std::runtime_error("SQLite hard heap limit unavailable");
      sqlite3_memory_highwater(1);
    }catch(...){if(changed){sqlite3_hard_heap_limit64(previous);sqlite3_soft_heap_limit64(previous_soft);}active.clear();throw;}
  }
  ~HeapBudget(){sqlite3_hard_heap_limit64(previous);sqlite3_soft_heap_limit64(previous_soft);active.clear();}
  HeapBudget(const HeapBudget &)=delete;HeapBudget & operator=(const HeapBudget &)=delete;
};
struct OwnedFile {
  std::filesystem::path path;bool created=false,keep=false;
  OwnedFile(const std::filesystem::path & input,Mode mode):path(std::filesystem::weakly_canonical(input)){
    if(mode==Mode::Create){
      const int fd=::open(path.c_str(),O_CREAT|O_EXCL|O_WRONLY,0600);
      if(fd<0)throw std::runtime_error("Cannot create new database (existing files require --resume): "+std::string(std::strerror(errno)));
      ::close(fd);created=true;
    }else if(!std::filesystem::is_regular_file(path))throw std::runtime_error("Checkpoint database is missing or not a regular file");
  }
  ~OwnedFile(){if(created&&!keep){std::error_code error;std::filesystem::remove(path,error);std::filesystem::remove(path.string()+"-wal",error);std::filesystem::remove(path.string()+"-shm",error);}}
};
struct Database {
  sqlite3 * handle=nullptr;
  ~Database(){if(handle)sqlite3_close_v2(handle);}
};
struct Statement {
  sqlite3_stmt * handle=nullptr;
  Statement()=default;
  Statement(sqlite3 * db,const char * sql){prepare(db,sql);}
  void prepare(sqlite3 * db,const char * sql){if(sqlite3_prepare_v2(db,sql,-1,&handle,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
  ~Statement(){if(handle)sqlite3_finalize(handle);}
  Statement(const Statement &)=delete;Statement & operator=(const Statement &)=delete;
};
class Store {
  HeapBudget budget_;
  OwnedFile file_;
  WriterLock writer_;
  Database db_;
  mutable Statement select_;
  Statement upsert_,metadata_;
  Mode mode_;size_t limit_;bool transaction_=false;uint64_t committed_updates_=0;
  void error(int rc) const{if(rc!=SQLITE_OK)throw std::runtime_error("SQLite: "+std::string(sqlite3_errmsg(db_.handle)));}
  void exec(const char * sql) const{char * message=nullptr;const int rc=sqlite3_exec(db_.handle,sql,nullptr,nullptr,&message);if(rc!=SQLITE_OK){const std::string reason=message?message:sqlite3_errmsg(db_.handle);sqlite3_free(message);throw std::runtime_error("SQLite: "+reason);}}
  int integer(const char * sql) const{Statement q(db_.handle,sql);if(sqlite3_step(q.handle)!=SQLITE_ROW)throw std::runtime_error("Cannot read SQLite configuration");return sqlite3_column_int(q.handle,0);}
  void memory_snapshot(const LoadProgress & progress){
    if(mode_!=Mode::ReadOnly)throw std::invalid_argument("Memory snapshot requires read-only source");
    const uint64_t pages=uint64_t(integer("PRAGMA page_count"));
    if(progress)progress("sqlite_snapshot_pages",0,pages);
    Database memory;error(sqlite3_open_v2(":memory:",&memory.handle,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOMUTEX|SQLITE_OPEN_PRIVATECACHE,nullptr));
    sqlite3_backup * backup=sqlite3_backup_init(memory.handle,"main",db_.handle,"main");
    if(!backup)throw std::runtime_error("Cannot create in-memory SQLite snapshot: "+std::string(sqlite3_errmsg(memory.handle)));
    int result=SQLITE_OK;
    try{
      do{result=sqlite3_backup_step(backup,4096);
        if(result!=SQLITE_OK&&result!=SQLITE_DONE)throw std::runtime_error("SQLite snapshot failed (increase --memory-mib if out of memory): "+std::string(sqlite3_errmsg(memory.handle)));
        if(progress)progress("sqlite_snapshot_pages",uint64_t(sqlite3_backup_pagecount(backup)-sqlite3_backup_remaining(backup)),uint64_t(sqlite3_backup_pagecount(backup)));
      }while(result==SQLITE_OK);
    }catch(...){sqlite3_backup_finish(backup);throw;}
    if(sqlite3_backup_finish(backup)!=SQLITE_OK)throw std::runtime_error("Cannot finish SQLite memory snapshot");
    std::swap(memory.handle,db_.handle); // Old read transaction closes with memory, releasing source promptly.
    transaction_=false;
    error(sqlite3_db_config(db_.handle,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr));
    sqlite3_limit(db_.handle,SQLITE_LIMIT_LENGTH,65536);
    exec("PRAGMA trusted_schema=OFF; BEGIN");transaction_=true;
  }
  void done(sqlite3_stmt * stmt) const{const int rc=sqlite3_step(stmt);sqlite3_reset(stmt);sqlite3_clear_bindings(stmt);if(rc!=SQLITE_DONE)throw std::runtime_error("SQLite: "+std::string(sqlite3_errmsg(db_.handle)));}
  static void valid_row(uint64_t id,const Row & row){
    if(!row.updates||row.averaged>row.updates||row.checksum!=row_checksum(id,row))throw std::runtime_error("Policy row checksum/counter mismatch at "+std::to_string(id));
    for(int a=0;a<ACTIONS;a++)if(!std::isfinite(row.regret[a])||!std::isfinite(row.sum[a])||row.sum[a]<0)throw std::runtime_error("Invalid policy float at "+std::to_string(id));
  }
public:
  State state;
  Store(const std::filesystem::path & path,Mode mode,size_t bytes,State initial,size_t snapshot_bytes=0,const LoadProgress & progress={})
    :budget_(std::max(bytes,snapshot_bytes),snapshot_bytes!=0),file_(path,mode),writer_(file_.path,mode),mode_(mode),limit_(bytes){
    const int flags=(mode==Mode::ReadOnly?SQLITE_OPEN_READONLY:SQLITE_OPEN_READWRITE)|SQLITE_OPEN_NOMUTEX|SQLITE_OPEN_PRIVATECACHE;
    error(sqlite3_open_v2(file_.path.c_str(),&db_.handle,flags,nullptr));
    sqlite3_extended_result_codes(db_.handle,1);sqlite3_busy_timeout(db_.handle,1000);
    sqlite3_limit(db_.handle,SQLITE_LIMIT_LENGTH,65536);
    error(sqlite3_db_config(db_.handle,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr));
    exec("PRAGMA mmap_size=0; PRAGMA temp_store=FILE; PRAGMA trusted_schema=OFF; PRAGMA cache_spill=ON;");
    const size_t reserve=bytes/4; // Leave headroom for page headers, statements and integrity scans.
    exec(("PRAGMA cache_size=-"+std::to_string((bytes-reserve)/1024)).c_str());
    if(mode==Mode::Create){
      exec("PRAGMA page_size=4096; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA wal_autocheckpoint=0;");
      begin_write();
      exec("PRAGMA application_id=1415004998; PRAGMA user_version=1; CREATE TABLE solver_state(id INTEGER PRIMARY KEY CHECK(id=1),data BLOB NOT NULL CHECK(length(data)<=65536)); CREATE TABLE policy_rows(id INTEGER PRIMARY KEY CHECK(id>=0),data BLOB NOT NULL CHECK(length(data)=864));");
      state=std::move(initial);
    }else{
      if(integer("PRAGMA application_id")!=1415004998||integer("PRAGMA user_version")!=1)throw std::runtime_error("Not a supported Taiwanese disk checkpoint");
      if(mode==Mode::Resume){
        exec("PRAGMA synchronous=FULL; PRAGMA wal_autocheckpoint=0;");
        if(sqlite3_wal_checkpoint_v2(db_.handle,nullptr,SQLITE_CHECKPOINT_TRUNCATE,nullptr,nullptr)!=SQLITE_OK)
          throw std::runtime_error("Cannot truncate the recovered WAL before training; close readers or increase the memory budget");
        begin_write();
      }
      else{exec("BEGIN");transaction_=true;}
      Statement q(db_.handle,"SELECT data FROM solver_state WHERE id=1");
      if(sqlite3_step(q.handle)!=SQLITE_ROW)throw std::runtime_error("Missing disk checkpoint metadata");
      state=decode(sqlite3_column_blob(q.handle,0),sqlite3_column_bytes(q.handle,0));committed_updates_=state.updates;
      if(state.game!=initial.game||state.rows!=initial.rows||state.actions!=initial.actions)throw std::runtime_error("Disk checkpoint game/index/rules mismatch");
    }
    if(snapshot_bytes)memory_snapshot(progress);
    select_.prepare(db_.handle,"SELECT data FROM policy_rows WHERE id=?1");
    if(mode!=Mode::ReadOnly){
      upsert_.prepare(db_.handle,"INSERT INTO policy_rows(id,data) VALUES(?1,?2) ON CONFLICT(id) DO UPDATE SET data=excluded.data");
      metadata_.prepare(db_.handle,"INSERT INTO solver_state(id,data) VALUES(1,?1) ON CONFLICT(id) DO UPDATE SET data=excluded.data");
    }
    if(sqlite3_memory_used()<=0)throw std::runtime_error("SQLite memory accounting is unavailable");
    if(mode==Mode::Create){commit();file_.keep=true;}
    if(mode==Mode::Resume)verify();
  }
  void begin_write(){if(mode_==Mode::ReadOnly)throw std::runtime_error("Read-only checkpoint");if(!transaction_){exec("BEGIN IMMEDIATE");transaction_=true;}}
  Row row(uint64_t id) const{
    if(id>=state.rows)throw std::out_of_range("Disk policy row");
    auto * q=select_.handle;sqlite3_reset(q);sqlite3_clear_bindings(q);error(sqlite3_bind_int64(q,1,sqlite3_int64(id)));
    const int rc=sqlite3_step(q);Row out{};
    if(rc==SQLITE_ROW){
      if(sqlite3_column_type(q,0)!=SQLITE_BLOB||sqlite3_column_bytes(q,0)!=sizeof(Row)){sqlite3_reset(q);throw std::runtime_error("Invalid disk policy row size");}
      std::memcpy(&out,sqlite3_column_blob(q,0),sizeof out);sqlite3_reset(q);valid_row(id,out);
    }else{sqlite3_reset(q);if(rc!=SQLITE_DONE)throw std::runtime_error("SQLite: "+std::string(sqlite3_errmsg(db_.handle)));}
    return out;
  }
  void update(uint64_t id,const Row & old,Row next){
    begin_write();if(id>=state.rows)throw std::out_of_range("Disk policy row");
    if(state.updates-committed_updates_>=20000)throw std::runtime_error("Checkpoint required at the bounded transaction limit");
    next.checksum=row_checksum(id,next);valid_row(id,next);
    if(next.updates!=old.updates+1||next.averaged<old.averaged||next.averaged>old.averaged+1)throw std::runtime_error("Invalid policy update counters");
    error(sqlite3_bind_int64(upsert_.handle,1,sqlite3_int64(id)));
    error(sqlite3_bind_blob(upsert_.handle,2,&next,sizeof next,SQLITE_TRANSIENT));done(upsert_.handle);
    ++state.updates;state.averaged+=next.averaged-old.averaged;state.stored+=old.updates==0;
    state.digest^=old.checksum^next.checksum;
  }
  void commit(){
    begin_write();const auto blob=encode(state);
    error(sqlite3_bind_blob(metadata_.handle,1,blob.data(),int(blob.size()),SQLITE_TRANSIENT));done(metadata_.handle);
    exec("COMMIT");transaction_=false;committed_updates_=state.updates;
    const int rc=sqlite3_wal_checkpoint_v2(db_.handle,nullptr,SQLITE_CHECKPOINT_TRUNCATE,nullptr,nullptr);
    if(rc!=SQLITE_OK)throw std::runtime_error("Checkpoint committed, but WAL truncation failed (a reader may hold an older snapshot): "+std::string(sqlite3_errmsg(db_.handle)));
  }
  void verify(const std::function<void(uint64_t,const Row &)> & visit={},const LoadProgress & progress={}) const{
    if(progress)progress("sqlite_integrity",0,1);
    Statement integrity(db_.handle,"PRAGMA quick_check(1)");
    if(sqlite3_step(integrity.handle)!=SQLITE_ROW||std::string(reinterpret_cast<const char *>(sqlite3_column_text(integrity.handle,0)))!="ok")throw std::runtime_error("SQLite integrity check failed");
    sqlite3_reset(integrity.handle);
    if(progress){progress("sqlite_integrity",1,1);progress("sqlite_validate_rows",0,state.stored);}
    Statement scan(db_.handle,"SELECT id,data FROM policy_rows ORDER BY id");
    uint64_t count=0,updates=0,averaged=0,digest=0;int rc=SQLITE_OK;
    while((rc=sqlite3_step(scan.handle))==SQLITE_ROW){
      const auto id=sqlite3_column_int64(scan.handle,0);
      if(id<0||uint64_t(id)>=state.rows||sqlite3_column_type(scan.handle,1)!=SQLITE_BLOB||sqlite3_column_bytes(scan.handle,1)!=sizeof(Row))throw std::runtime_error("Invalid stored policy row");
      Row r;std::memcpy(&r,sqlite3_column_blob(scan.handle,1),sizeof r);valid_row(uint64_t(id),r);
      if(updates>std::numeric_limits<uint64_t>::max()-r.updates||averaged>std::numeric_limits<uint64_t>::max()-r.averaged)throw std::runtime_error("Disk checkpoint count overflow");
      ++count;updates+=r.updates;averaged+=r.averaged;digest^=r.checksum;
      if(visit)visit(uint64_t(id),r);
      if(progress&&count%16384==0)progress("sqlite_validate_rows",count,state.stored);
    }
    if(rc!=SQLITE_DONE)throw std::runtime_error("SQLite: "+std::string(sqlite3_errmsg(db_.handle)));
    if(count!=state.stored||updates!=state.updates||averaged!=state.averaged||digest!=state.digest)throw std::runtime_error("Disk checkpoint aggregate checksum/counter mismatch");
    if(progress)progress("sqlite_validate_rows",count,state.stored);
  }
  size_t memory_limit() const{return limit_;}
  sqlite3_int64 memory_highwater() const{return sqlite3_memory_highwater(0);}
  sqlite3_int64 memory_used() const{return sqlite3_memory_used();}
  int cache_used() const{int current=0,high=0;error(sqlite3_db_status(db_.handle,SQLITE_DBSTATUS_CACHE_USED,&current,&high,0));return current;}
};

template<class Game> class Solver {
  const Game & game_;mutable Store store_;std::mt19937_64 rng_;bool failed_=false;int64_t last_checkpoint_=0;
  static void valid_batch(unsigned batch){
    if(batch<1||batch>256)throw std::invalid_argument("Conditional batch size must be 1..256");
    if constexpr(!requires(const Game & game,const typename Game::State & s,std::mt19937_64 & rng){game.conditional_deal(s,0,rng);})
      if(batch!=1)throw std::invalid_argument("Game does not support conditional batches");
  }
  static State initial(const Game & game,uint64_t seed,int64_t warmup,unsigned batch){
    valid_batch(batch);
    if(!seed||warmup<0||!game.num_infosets()||game.num_infosets()>uint64_t(std::numeric_limits<int64_t>::max())||game.max_actions()<1||game.max_actions()>ACTIONS)throw std::invalid_argument("Invalid disk solver configuration");
    if constexpr(requires { game.num_players(); })if(game.num_players()!=2)throw std::invalid_argument("Disk solver requires two players");
    State s;s.game=game.name();s.rows=game.num_infosets();s.actions=uint32_t(game.max_actions());s.seed=seed;s.warmup=warmup;s.batch_size=batch;
    std::mt19937_64 rng(MCCFR::detail::sampler_seed(seed,0));std::ostringstream text;text<<rng;s.rng=text.str();return s;
  }
  void count_sample(){if(store_.state.sampled_deals==std::numeric_limits<uint64_t>::max())throw std::overflow_error("Sample count overflow");++store_.state.sampled_deals;}
public:
  Solver(const Game & game,const std::filesystem::path & path,Mode mode,size_t memory_bytes,uint64_t seed=42,int64_t warmup=0,unsigned batch=1)
    :game_(game),store_(path,mode,memory_bytes,initial(game,seed,warmup,batch)){
    static_assert(Game::shared_simultaneous_policy);
    valid_batch(store_.state.batch_size);last_checkpoint_=iterations();std::istringstream text(store_.state.rng);text>>rng_;if(!text)throw std::runtime_error("Invalid disk checkpoint RNG state");text>>std::ws;if(!text.eof())throw std::runtime_error("Trailing RNG state data");
  }
  int64_t iterations() const{return store_.state.iterations;}
  const State & state() const{return store_.state;}
  Row raw_row(size_t row) const{return store_.row(row);}
  int64_t iterate(int64_t n,const std::function<bool()> & stop={}){
    if(failed_||n<0||n>std::numeric_limits<int64_t>::max()-iterations())throw std::invalid_argument("Invalid disk training request");
    store_.begin_write();const auto start=iterations();
    try{
      for(int64_t k=0;k<n;k++){
        if(stop&&stop())break;const int64_t it=++store_.state.iterations;
        for(int player=0;player<2;player++){
          const auto sampled=game_.deal(rng_);count_sample();
          auto snapshot=[&](size_t id,double * out){const auto row=store_.row(id);double total=0;for(int a=0;a<game_.max_actions();a++){out[a]=std::max(0.0,double(row.regret[a]));total+=out[a];}for(int a=0;a<game_.max_actions();a++)out[a]=total>0?out[a]/total:1.0/game_.max_actions();};
          auto update=[&](size_t id,const double * sigma,const double * values,double value,bool average){
            const auto old=store_.row(id);Row next=old;
            if(next.updates==std::numeric_limits<uint64_t>::max()||next.averaged==std::numeric_limits<uint64_t>::max())throw std::overflow_error("Policy counter overflow");
            for(int a=0;a<game_.max_actions();a++){next.regret[a]+=float(values[a]-value);if(average)next.sum[a]+=float(sigma[a]);}
            ++next.updates;next.averaged+=average;store_.update(id,old,next);
          };
          if(store_.state.batch_size==1)MCCFR::detail::shared_simultaneous_update(game_,sampled,player,it,store_.state.warmup,snapshot,update);
          else if constexpr(requires { game_.conditional_deal(sampled,player,rng_); }) {
            std::mt19937_64 conditional_rng(MCCFR::detail::conditional_seed(store_.state.seed,it,player));
            MCCFR::detail::shared_conditional_update(game_,sampled,player,it,store_.state.warmup,store_.state.batch_size,[&]{auto s=game_.conditional_deal(sampled,player,conditional_rng);count_sample();return s;},snapshot,update);
          }
          else throw std::invalid_argument("Game does not support conditional batches");
        }
        // Also bound WAL-index shared-memory mappings and disk growth between commits.
        if(iterations()-last_checkpoint_>=10000)checkpoint();
      }
    }catch(...){failed_=true;throw;}
    return iterations()-start;
  }
  void set_batch_size(unsigned batch){
    valid_batch(batch);if(failed_)throw std::runtime_error("Cannot change a failed solver");
    store_.begin_write();store_.state.batch_size=batch;
  }
  void checkpoint(){
    if(failed_)throw std::runtime_error("Failed training cannot be checkpointed; reopen the last committed checkpoint");
    try{std::ostringstream text;text<<rng_;store_.state.rng=text.str();store_.commit();last_checkpoint_=iterations();}
    catch(...){failed_=true;throw;}
  }
  void average_strategy(size_t id,int actions,double * out) const{
    if(actions!=game_.max_actions())throw std::invalid_argument("Wrong disk action count");const auto row=store_.row(id);double total=0;
    for(int a=0;a<actions;a++)total+=(out[a]=row.sum[a]);for(int a=0;a<actions;a++)out[a]=total>0?out[a]/total:1.0/actions;
  }
  std::vector<double> average_strategy(size_t id,int actions) const{std::vector<double> out(actions);average_strategy(id,actions,out.data());return out;}
  double visits(size_t id) const{const auto row=store_.row(id);return double(row.averaged);}
  void verify() const{store_.verify();}
  size_t memory_limit() const{return store_.memory_limit();}
  sqlite3_int64 memory_highwater() const{return store_.memory_highwater();}
  sqlite3_int64 memory_used() const{return store_.memory_used();}
  int cache_used() const{return store_.cache_used();}
};
using CanonicalSolver=Solver<SharedCanonicalGame>;
}
#endif
