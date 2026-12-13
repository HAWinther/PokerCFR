#include "TaiwaneseTop4.h"
#include "TaiwaneseJokerTop4.h"
#include "TaiwaneseJokerResponse.h"
#include "TaiwaneseSharedGame.h"
#include <thread>
#include <iostream>
#include <chrono>
#include <mutex>
using namespace TAIWANESE;
namespace J=TAIWANESE::joker;
using Clock=std::chrono::steady_clock;
struct Moment {
    uint64_t n=0; double mean=0,m2=0;
    void add(double x){++n;const double d=x-mean;mean+=d/double(n);m2+=d*(x-mean);}
    void merge(const Moment &b){if(!b.n)return;if(!n){*this=b;return;}const double d=b.mean-mean;const auto total=n+b.n;m2+=b.m2+d*d*double(n)*double(b.n)/double(total);mean+=d*double(b.n)/double(total);n=total;}
    double se()const{return std::sqrt(std::max(0.0,m2)/double(n-1)/double(n));}
};
std::mutex output_mutex;
static std::array<double,5> components(const PartTables &p,int a,int b){
    std::array<double,5> v{};bool win=true,lose=true;
    for(int board=0;board<2;board++){
        const auto x=action_ranks(p[0][board],a),y=action_ranks(p[1][board],b);
        for(int r=0;r<3;r++){
            const int sign=(x.ranks[r]>y.ranks[r])-(x.ranks[r]<y.ranks[r]);
            v[r]+=(r+1)*sign;win=win&&sign>0;lose=lose&&sign<0;
        }
    }
    v[3]=8*(int(win)-int(lose));for(int r=0;r<4;r++)v[4]+=v[r];return v;
}
static void print_moments(const std::array<Moment,5> &m){
    std::cout<<'[';for(int i=0;i<5;i++){if(i)std::cout<<',';std::cout<<"{\"mean\":"<<m[i].mean<<",\"se\":"<<m[i].se()<<",\"margin95\":"<<1.96*m[i].se()<<'}';}std::cout<<']';
}
template<class Policy,class Draw,class Opponent>
static void run(const char *name,const Policy &policy,Draw draw,Opponent opponent,const Hand &text_hand,uint64_t selection,uint64_t holdout,unsigned threads,uint64_t seed){
    const auto begin=Clock::now();
    struct Work {std::array<double,ACTIONS> sum{};std::vector<std::array<Moment,5>> sets;std::array<Moment,5> difference;};
    std::vector<Work> work(threads);std::vector<std::thread> pool;
    for(unsigned t=0;t<threads;t++)pool.emplace_back([&,t]{
        std::mt19937_64 rng(seed+uint64_t(t)*0x9e3779b97f4a7c15ULL);
        for(uint64_t i=t;i<selection;i+=threads){const auto d=draw(rng);const auto p=J::evaluate(d);const auto q=opponent(d.hands[1]);const auto matrix=payoff_matrix(p);const auto v=mixture_values(matrix,q,0);for(int a=0;a<ACTIONS;a++)work[t].sum[a]+=v[a];}
    });
    for(auto &t:pool)t.join();pool.clear();
    std::array<double,ACTIONS> mean{};for(int a=0;a<ACTIONS;a++){for(const auto &w:work)mean[a]+=w.sum[a];mean[a]/=double(selection);}
    const int chosen=int(std::max_element(mean.begin(),mean.end())-mean.begin());
    const int reference=action_id(0,(1<<5)|(1<<6)),shown=action_id(0,(1<<1)|(1<<2));
    std::vector<int> sets{reference,shown};if(chosen!=reference&&chosen!=shown)sets.push_back(chosen);
    {std::lock_guard guard(output_mutex);std::cerr<<name<<" selection_complete best_action "<<chosen<<" best_set "<<set_text(text_hand,chosen)<<std::endl;}
    for(auto &w:work)w.sets.resize(sets.size());
    for(unsigned t=0;t<threads;t++)pool.emplace_back([&,t]{
        std::mt19937_64 rng((seed^0xa0761d6478bd642fULL)+uint64_t(t)*0x9e3779b97f4a7c15ULL);
        uint64_t completed=0;
        for(uint64_t i=t;i<holdout;i+=threads){
            const auto d=draw(rng);const auto p=J::evaluate(d);const auto q=opponent(d.hands[1]);
            std::vector<std::array<double,5>> ev(sets.size());
            for(int b=0;b<ACTIONS;b++)if(q[b]>0){
                for(size_t a=0;a<sets.size();a++){const auto v=components(p,sets[a],b);for(int r=0;r<5;r++)ev[a][r]+=q[b]*v[r];}
            }
            for(size_t a=0;a<sets.size();a++)for(int r=0;r<5;r++)work[t].sets[a][r].add(ev[a][r]);
            for(int r=0;r<5;r++)work[t].difference[r].add(ev[0][r]-ev[1][r]);
            if(t==0&&++completed%50000==0){std::lock_guard guard(output_mutex);std::cerr<<name<<" holdout_approx "<<completed*threads<<" / "<<holdout<<std::endl;}
        }
    });
    for(auto &t:pool)t.join();
    std::vector<std::array<Moment,5>> stats(sets.size());std::array<Moment,5> diff{};
    for(const auto &w:work){for(size_t a=0;a<sets.size();a++)for(int r=0;r<5;r++)stats[a][r].merge(w.sets[a][r]);for(int r=0;r<5;r++)diff[r].merge(w.difference[r]);}
    std::cout<<std::setprecision(14)<<"{\"variant\":\""<<name<<"\",\"iterations\":"<<policy.iterations()<<",\"digest\":\""<<policy.digest()<<"\",\"selection\":"<<selection<<",\"holdout\":"<<holdout<<",\"threads\":"<<threads<<",\"seed\":"<<seed<<",\"selected_action\":"<<chosen<<",\"sets\":[";
    for(size_t a=0;a<sets.size();a++){if(a)std::cout<<',';std::cout<<"{\"action\":"<<sets[a]<<",\"set\":\""<<set_text(text_hand,sets[a])<<"\",\"components\":";print_moments(stats[a]);std::cout<<'}';}
    std::cout<<"],\"reference_minus_shown\":";print_moments(diff);std::cout<<",\"seconds\":"<<std::chrono::duration<double>(Clock::now()-begin).count()<<"}"<<std::endl;
}
int main(int argc,char **argv){
    try{
        if(argc!=3)throw std::invalid_argument("Usage: compare NATURAL.bin JOKER.bin");
        const auto hero=parse_hand("Kd 6c 6s 8c 7s 5d 4d");J::Hand h{};for(int i=0;i<7;i++)h[i]=uint8_t(card_id(hero[i]));
        const top4::Policy natural(argv[1]);const J::top4::Policy joker(argv[2]);
        // Use the same validated natural-rank kernel for both models; only physical
        // dealing and the private-hand policy differ. A natural dealer excludes jokers.
        const ConditionalDealer dealer(hero);const SharedCanonicalGame game;const J::Game jgame;
        const auto ndraw=[&](std::mt19937_64 &rng){const auto d=dealer.deal(rng);J::Deal out{};for(int p=0;p<2;p++)for(int i=0;i<7;i++)out.hands[p][i]=uint8_t(card_id(d.hands[p][i]));for(int b=0;b<2;b++)for(int i=0;i<5;i++)out.board[b][i]=uint8_t(card_id(d.board[b][i]));return out;};
        const auto nopp=[&](const J::Hand &hand){Hand cards;for(int i=0;i<7;i++)cards[i]=Card(hand[i]);return frozen_policy(game,natural,cards);};
        const auto jdraw=[&](std::mt19937_64 &rng){return J::random_deal(rng,&h);};
        const auto jopp=[&](const J::Hand &hand){return J::frozen_policy(jgame,joker,hand);};
        (void)J::wild_tables();
        run("natural",natural,ndraw,nopp,hero,50000,2000000,6,456);
        run("joker",joker,jdraw,jopp,hero,50000,2000000,6,456);
        return 0;
    }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
