#define main comparison_main
#include "compare.cpp"
#undef main
int main(){
 std::mt19937_64 rng(789);
 for(int n=0;n<200;n++){
  const auto d=J::random_deal(rng);const auto p=J::evaluate(d);const auto m=payoff_matrix(p);
  for(int a:{0,14})for(int b=0;b<ACTIONS;b++){
   const auto c=components(p,a,b);double sum=0;for(int r=0;r<4;r++)sum+=c[r];
   if(c[4]!=sum||c[4]!=payoff(p,a,b)||c[4]!=m[a*ACTIONS+b])throw std::runtime_error("Component score mismatch");
  }
 }
 std::cout<<"42,000 component totals agree with native direct scoring and payoff matrices.\n";
}
