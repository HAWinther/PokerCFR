#include <fstream>
#include <iomanip>
#include <iostream>
#include "TaiwaneseDiskSolver.h"
struct View {
  const TAIWANESE::disk::CanonicalSolver & solver;bool shifted;
  void average_strategy(size_t id,int actions,double * out) const{
    const auto row=solver.raw_row(id);double positive=0;
    for(int a=0;a<actions;a++){out[a]=std::max(0.0,double(row.regret[a]));positive+=out[a];}
    for(int a=0;a<actions;a++)out[a]=positive>0?out[a]/positive:1.0/actions;
    if(!shifted)return;
    if(!row.averaged){std::fill(out,out+actions,1.0/actions);return;}
    double total=0;
    for(int a=0;a<actions;a++){out[a]=std::max(0.0,double(row.sum[a])-1.0/actions+out[a]);total+=out[a];}
    for(int a=0;a<actions;a++)out[a]=total>0?out[a]/total:1.0/actions;
  }
};
int main(int argc,char ** argv){try{
  if(argc!=4)throw std::invalid_argument("policy_view database current|shifted output.csv");
  const std::string mode=argv[2];if(mode!="current"&&mode!="shifted")throw std::invalid_argument("Unknown view");
  TAIWANESE::SharedCanonicalGame game;TAIWANESE::disk::CanonicalSolver solver(game,argv[1],TAIWANESE::disk::Mode::ReadOnly,64*1024*1024);
  if(solver.state().warmup)throw std::invalid_argument("Endpoint diagnostic requires zero-start/warmup-zero provenance");
  View view{solver,mode=="shifted"};std::ofstream csv(argv[3]);if(!csv)throw std::runtime_error("Cannot create CSV");
  csv<<std::setprecision(17)<<"index,canonical_id,selected_action,response_ev,policy_ev,gain\n";
  const auto r=TAIWANESE::evaluate_response(game,view,500,100,200,123,[&](const TAIWANESE::ResponseObservation & o){csv<<o.index<<","<<o.canonical_id<<","<<o.action<<","<<o.response_ev<<","<<o.policy_ev<<","<<o.gain<<"\n";});
  csv.close();if(!csv)throw std::runtime_error("Cannot finish CSV");
  std::cout<<std::setprecision(12)<<"Read-only diagnostic policy "<<mode<<" iterations "<<solver.iterations()<<" hands 500 selection 100 holdout 200 gain "<<r.gain<<" SE "<<r.standard_error<<" approximate_95_margin "<<1.96*r.standard_error<<"\n";
  return 0;
}catch(const std::exception & e){std::cerr<<e.what()<<"\n";return 1;}}
