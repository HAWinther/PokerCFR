#ifndef POKERCFR_TAIWANESE_H
#define POKERCFR_TAIWANESE_H
#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <random>
#include <stdexcept>
#include "Card.h"
#include "EvaluatorHigh.h"

namespace TAIWANESE {
using Card = CARDS::Card;
using Rank = EVALUATORS::RANKING_TYPE;
using Hand = std::array<Card,7>;
using Board = std::array<Card,5>;
constexpr int ACTIONS = 105;
struct Rules {
  std::array<int,3> weights{1,2,3};
  int scoop = 8;
  int boards = 2;
  void validate() const {
    if(boards < 1 || boards > 2 || scoop < 0 || scoop > 1000) throw std::invalid_argument("Invalid Taiwanese rules");
    for(int w : weights) if(w < 0 || w > 1000) throw std::invalid_argument("Invalid Taiwanese weight");
  }
  int bound() const { return boards * std::accumulate(weights.begin(),weights.end(),0) + scoop; }
};
struct Action {
  uint8_t top;
  std::array<uint8_t,2> middle;
  std::array<uint8_t,4> bottom;
};
inline const std::array<Action,ACTIONS> & actions() {
  static const auto result = [] {
    std::array<Action,ACTIONS> out{}; int n = 0;
    for(int top=0;top<7;top++) for(int a=0;a<7;a++) for(int b=a+1;b<7;b++) {
      if(a==top || b==top) continue;
      Action action{}; action.top=uint8_t(top); action.middle={uint8_t(a),uint8_t(b)};
      int k=0;for(int c=0;c<7;c++) if(c!=top && c!=a && c!=b) action.bottom[k++]=uint8_t(c);
      out[n++]=action;
    }
    return out;
  }();
  return result;
}
inline int pair_index(int a,int b) {
  if(a>b) std::swap(a,b);
  return a*(13-a)/2+b-a-1;
}
inline int triple_index(int a,int b,int c) {
  int n=0;
  for(int i=0;i<7;i++) for(int j=i+1;j<7;j++) for(int k=j+1;k<7;k++,n++)
    if(i==a && j==b && k==c) return n;
  throw std::logic_error("Invalid triple");
}
inline int bottom_index(const std::array<uint8_t,4> & bottom) {
  std::array<int,3> excluded{};int k=0;
  for(int i=0;i<7;i++) if(std::find(bottom.begin(),bottom.end(),i)==bottom.end()) excluded[k++]=i;
  return triple_index(excluded[0],excluded[1],excluded[2]);
}
struct Deal {
  std::array<Hand,2> hands;
  std::array<Board,2> board;
};
inline int card_id(const Card & c) { return c.get_suit()*13+c.get_rank(); }
inline void validate(const Deal & deal,const Rules & rules={}) {
  rules.validate();uint64_t seen=0;
  auto add=[&](const Card & c) {
    // Default-constructed Card is not a valid physical card.
    const auto suit=c.get_suit_bits(),rank=c.get_rank_bits();
    if(!std::has_single_bit(suit)||!std::has_single_bit(rank)||rank>=(1u<<13)||suit>8) throw std::invalid_argument("Invalid natural card");
    const auto bit=uint64_t(1)<<card_id(c);
    if(seen&bit) throw std::invalid_argument("Duplicate card in deal");
    seen|=bit;
  };
  for(const auto & h:deal.hands)for(const auto & c:h)add(c);
  for(int b=0;b<rules.boards;b++)for(const auto & c:deal.board[b])add(c);
}
inline Deal random_deal(std::mt19937_64 & rng) {
  std::array<int,52> deck{};std::iota(deck.begin(),deck.end(),0);
  // Partial shuffle: physical chance sampling, not uniform canonical-hand sampling.
  for(int i=0;i<24;i++){std::uniform_int_distribution<int> pick(i,51);std::swap(deck[i],deck[pick(rng)]);}
  Deal deal{};int n=0;for(auto & h:deal.hands)for(auto & c:h)c=Card(deck[n++]);
  for(auto & b:deal.board)for(auto & c:b)c=Card(deck[n++]);
  return deal;
}
struct Parts {
  std::array<Rank,7> top{};
  std::array<Rank,21> middle{};
  std::array<Rank,35> bottom{};
};
inline Rank reference_high(const Card * cards,int n) {
  Rank best=0;std::array<Card,5> five{};
  for(int a=0;a<n;a++)for(int b=a+1;b<n;b++)for(int c=b+1;c<n;c++)for(int d=c+1;d<n;d++)for(int e=d+1;e<n;e++){
    five={cards[a],cards[b],cards[c],cards[d],cards[e]};
    best=std::max(best,EVALUATORS::HighPoker::ComputeRankingHigh(five.data(),5));
  }
  return best;
}
inline Parts evaluate_parts(const Hand & hand,const Board & board,bool reference=false) {
  Parts out;std::array<Rank,21> omaha_pairs{};std::array<Card,7> cards{};
  std::copy(board.begin(),board.end(),cards.begin());
  for(int a=0;a<7;a++){
    cards[5]=hand[a];out.top[a]=reference?reference_high(cards.data(),6):EVALUATORS::HighPoker::FastRankingHigh(cards.data(),6);
    for(int b=a+1;b<7;b++){
      cards[6]=hand[b];const int p=pair_index(a,b);
      out.middle[p]=reference?reference_high(cards.data(),7):EVALUATORS::HighPoker::FastRankingHigh(cards.data(),7);
      std::array<Card,5> five{hand[a],hand[b],Card(0),Card(1),Card(2)};
      for(int i=0;i<5;i++)for(int j=i+1;j<5;j++)for(int k=j+1;k<5;k++){
        five[2]=board[i];five[3]=board[j];five[4]=board[k];
        const Rank rank=reference?EVALUATORS::HighPoker::ComputeRankingHigh(five.data(),5):EVALUATORS::HighPoker::FastRankingHigh5(five.data());
        omaha_pairs[p]=std::max(omaha_pairs[p],rank);
      }
    }
  }
  for(int a=0;a<7;a++)for(int b=a+1;b<7;b++)for(int c=b+1;c<7;c++){
    std::array<int,4> bottom{};int n=0;
    for(int k=0;k<7;k++)if(k!=a&&k!=b&&k!=c)bottom[n++]=k;
    Rank best=0;
    for(int i=0;i<4;i++)for(int j=i+1;j<4;j++){
      if(!reference)best=std::max(best,omaha_pairs[pair_index(bottom[i],bottom[j])]);
      else {
        std::array<Card,5> five{hand[bottom[i]],hand[bottom[j]],Card(0),Card(1),Card(2)};
        for(int x=0;x<5;x++)for(int y=x+1;y<5;y++)for(int z=y+1;z<5;z++){
          five[2]=board[x];five[3]=board[y];five[4]=board[z];
          best=std::max(best,EVALUATORS::HighPoker::ComputeRankingHigh(five.data(),5));
        }
      }
    }
    out.bottom[triple_index(a,b,c)]=best;
  }
  return out;
}
struct ActionParts { uint8_t top,middle,bottom; };
inline const std::array<ActionParts,ACTIONS> & action_parts(){
  static const auto table=[] {
    std::array<ActionParts,ACTIONS> out{};
    for(int i=0;i<ACTIONS;i++){const auto & a=actions()[i];out[i]={a.top,uint8_t(pair_index(a.middle[0],a.middle[1])),uint8_t(bottom_index(a.bottom))};}
    return out;
  }();return table;
}
struct ActionRanks { std::array<Rank,3> ranks{}; };
inline ActionRanks action_ranks(const Parts & parts,int action) {
  const auto & a=action_parts().at(size_t(action));
  return {{parts.top[a.top],parts.middle[a.middle],parts.bottom[a.bottom]}};
}
using PartTables=std::array<std::array<Parts,2>,2>; // player, board
inline PartTables evaluate(const Deal & deal,const Rules & rules={},bool reference=false) {
  validate(deal,rules);PartTables parts{};
  for(int p=0;p<2;p++)for(int b=0;b<rules.boards;b++)parts[p][b]=evaluate_parts(deal.hands[p],deal.board[b],reference);
  return parts;
}
inline int payoff(const PartTables & parts,int a,int b,const Rules & rules={}) {
  rules.validate();
  int value=0;bool scoop0=true,scoop1=true;
  for(int board=0;board<rules.boards;board++){
    const auto x=action_ranks(parts[0][board],a),y=action_ranks(parts[1][board],b);
    for(int row=0;row<3;row++){
      const int sign=(x.ranks[row]>y.ranks[row])-(x.ranks[row]<y.ranks[row]);
      value+=rules.weights[row]*sign;scoop0=scoop0&&sign>0;scoop1=scoop1&&sign<0;
    }
  }
  return value+rules.scoop*(int(scoop0)-int(scoop1));
}
// Independent chosen-set oracle: construct cards directly from Action, not part-table indices.
inline ActionRanks reference_action_ranks(const Hand & hand,const Board & board,int action){
  const auto & a=actions().at(size_t(action));std::array<Card,7> cards{};std::copy(board.begin(),board.end(),cards.begin());
  cards[5]=hand[a.top];const Rank top=reference_high(cards.data(),6);
  cards[5]=hand[a.middle[0]];cards[6]=hand[a.middle[1]];const Rank middle=reference_high(cards.data(),7);Rank bottom=0;
  std::array<Card,5> five{};
  for(int i=0;i<4;i++)for(int j=i+1;j<4;j++){
    five[0]=hand[a.bottom[i]];five[1]=hand[a.bottom[j]];
    for(int x=0;x<5;x++)for(int y=x+1;y<5;y++)for(int z=y+1;z<5;z++){
      five[2]=board[x];five[3]=board[y];five[4]=board[z];bottom=std::max(bottom,EVALUATORS::HighPoker::ComputeRankingHigh(five.data(),5));
    }
  }
  return {{top,middle,bottom}};
}
inline int reference_payoff(const Deal & deal,int a,int b,const Rules & rules={}){
  validate(deal,rules);int value=0;bool all0=true,all1=true;
  for(int board=0;board<rules.boards;board++){
    const auto x=reference_action_ranks(deal.hands[0],deal.board[board],a),y=reference_action_ranks(deal.hands[1],deal.board[board],b);
    for(int row=0;row<3;row++){const int sign=(x.ranks[row]>y.ranks[row])-(x.ranks[row]<y.ranks[row]);value+=rules.weights[row]*sign;all0=all0&&sign>0;all1=all1&&sign<0;}
  }
  return value+rules.scoop*(int(all0)-int(all1));
}
using Matrix=std::array<int16_t,ACTIONS*ACTIONS>;
inline Matrix payoff_matrix_reference(const PartTables & parts,const Rules & rules={}) {
  rules.validate();Matrix matrix{};
  // Expand the 63 cached parts once; the dense loop contains only comparisons and sums.
  std::array<std::array<std::array<ActionRanks,ACTIONS>,2>,2> ranks{};
  for(int p=0;p<2;p++)for(int board=0;board<rules.boards;board++)for(int a=0;a<ACTIONS;a++)ranks[p][board][a]=action_ranks(parts[p][board],a);
  for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++){
    int value=0;bool all0=true,all1=true;
    for(int board=0;board<rules.boards;board++)for(int row=0;row<3;row++){
      const auto x=ranks[0][board][a].ranks[row],y=ranks[1][board][b].ranks[row];
      const int sign=(x>y)-(x<y);value+=rules.weights[row]*sign;all0=all0&&sign>0;all1=all1&&sign<0;
    }
    matrix[a*ACTIONS+b]=int16_t(value+rules.scoop*(int(all0)-int(all1)));
  }
  return matrix;
}
// Signed points occupy the high bits; low bits encode strict wins/losses across all boards.
// One 32-bit load per part then suffices in the dense kernel.
using PartComparison=int32_t;
template<size_t N,class Get> inline std::array<PartComparison,N*N> compare_parts(const PartTables & parts,const Rules & rules,int weight,Get get){
  std::array<PartComparison,N*N> out{};
  for(size_t i=0;i<N;i++)for(size_t j=0;j<N;j++){
    int points=0,flags=3;
    for(int b=0;b<rules.boards;b++){
      const auto x=get(parts[0][b])[i],y=get(parts[1][b])[j];const int sign=(x>y)-(x<y);
      points+=weight*sign;flags&=int(x>y)|(int(x<y)<<1);
    }
    out[i*N+j]=points*4+flags;
  }
  return out;
}
inline Matrix payoff_matrix(const PartTables & parts,const Rules & rules={}){
  rules.validate();
  const auto top=compare_parts<7>(parts,rules,rules.weights[0],[](const Parts & p)->const auto &{return p.top;});
  const auto middle=compare_parts<21>(parts,rules,rules.weights[1],[](const Parts & p)->const auto &{return p.middle;});
  const auto bottom=compare_parts<35>(parts,rules,rules.weights[2],[](const Parts & p)->const auto &{return p.bottom;});
  Matrix matrix{};const auto & action=action_parts();
  for(int a=0;a<ACTIONS;a++){
    const auto & x=action[a];const auto * tr=&top[x.top*7],* mr=&middle[x.middle*21],* dr=&bottom[x.bottom*35];
    for(int b=0;b<ACTIONS;b++){
      const auto & y=action[b];const int t=tr[y.top],m=mr[y.middle],d=dr[y.bottom],flags=t&m&d&3;
      matrix[a*ACTIONS+b]=int16_t((t>>2)+(m>>2)+(d>>2)+rules.scoop*((flags&1)-((flags>>1)&1)));
    }
  }
  return matrix;
}
inline std::array<double,ACTIONS> mixture_values(const Matrix & matrix,const std::array<double,ACTIONS> & opponent,int player){
  if(player<0||player>1)throw std::invalid_argument("Invalid player");
  std::array<double,ACTIONS> out{};
  for(int a=0;a<ACTIONS;a++)for(int b=0;b<ACTIONS;b++)out[a]+=opponent[b]*(player==0?matrix[a*ACTIONS+b]:-matrix[b*ACTIONS+a]);
  return out;
}

}
#endif
