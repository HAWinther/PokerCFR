#ifndef CFRTOYGAMES_HEADER
#define CFRTOYGAMES_HEADER

//=====================================================================================
// Small poker games with known solutions, used to validate the CFR solver.
//
// Kuhn poker: cards J, Q, K; ante 1; one betting round with a bet of 1.
//             The game value for the first player is -1/18.
// Leduc poker: cards J, J, Q, Q, K, K; ante 1; one private card each; two betting rounds (bet 2, then 4),
//             at most 2 bets per round; a public card before the second round; a pair with the public
//             card wins, otherwise the higher card. The game value for the first player is about -0.0856.
//=====================================================================================

#include <string>
#include <vector>

#include "CFR.h"

namespace CFR {

  // Builds the betting of one round. `bets_allowed` = maximum number of bets (bet + raises) in the round.
  // `on_round_end(contrib0, contrib1, history)` returns the node index where the hand continues after a call
  // or two checks; `on_fold(contrib0, contrib1, folder, history)` returns a terminal node.
  struct LimitRoundBuilder {
    std::vector<Node> & tree;
    double bet_size;
    int bets_allowed;
    std::function<int(double, double, const std::string &)> on_round_end;
    std::function<int(double, double, int, const std::string &)> on_fold;

    int add(Node n) { tree.push_back(std::move(n)); return int(tree.size()) - 1; }

    // Player `p` to act; `bets` made so far in the round; `checked` = the first player checked
    int build(int p, double c0, double c1, int bets, bool checked, const std::string & history) {
      const int id = add(Node{});
      Node n;
      n.type = Node::DECISION;
      n.player = p;
      n.history = history;
      const double to_call = p == 0 ? c1 - c0 : c0 - c1;
      std::vector<std::pair<std::string,int>> actions;
      if(to_call > 0) {
        actions.push_back({"fold", on_fold(c0, c1, p, history + "f")});
        const double n0 = p == 0 ? c1 : c0, n1 = p == 1 ? c0 : c1;
        actions.push_back({"call", on_round_end(n0, n1, history + "c")});
        if(bets < bets_allowed) {
          const double r0 = p == 0 ? c1 + bet_size : c0, r1 = p == 1 ? c0 + bet_size : c1;
          actions.push_back({"raise", build(1 - p, r0, r1, bets + 1, false, history + "r")});
        }
      } else {
        actions.push_back({"check", checked ? on_round_end(c0, c1, history + "k") : build(1 - p, c0, c1, bets, true, history + "k")});
        const double b0 = p == 0 ? c0 + bet_size : c0, b1 = p == 1 ? c1 + bet_size : c1;
        actions.push_back({"bet", build(1 - p, b0, b1, bets + 1, false, history + "b")});
      }
      for(auto & [label, child] : actions) { n.labels.push_back(label); n.children.push_back(child); }
      tree[id] = n;
      return id;
    }
  };

  //=====================================================================================
  class KuhnGame : public Game {
    public:
      KuhnGame() {
        LimitRoundBuilder b{tree_, 1.0, 1,
          [&](double c0, double c1, const std::string & h) { return terminal(c0, c1, -1, h); },
          [&](double c0, double c1, int folder, const std::string & h) { return terminal(c0, c1, folder, h); }};
        b.build(0, 1.0, 1.0, 0, false, "");
      }
      std::string name() const override { return "Kuhn poker"; }
      const std::vector<Node> & tree() const override { return tree_; }
      int num_hands(int) const override { return 3; }
      std::string hand_name(int, int hand) const override { return std::string(1, "JQK"[hand]); }

      void terminal_values(int t, int player, const double * opp, double * values) const override {
        const auto & T = terms[t];
        for(int h = 0; h < 3; h++) {
          values[h] = 0;
          for(int o = 0; o < 3; o++) {
            if(o == h) continue;
            double u;   // payoff for `player`
            const double mine = player == 0 ? T.c0 : T.c1, theirs = player == 0 ? T.c1 : T.c0;
            if(T.folder >= 0) u = T.folder == player ? -mine : theirs;
            else u = h > o ? theirs : -mine;
            values[h] += opp[o] * u / 6.0;   // P(deal) = 1/6
          }
        }
      }

    private:
      struct Terminal { double c0, c1; int folder; };
      std::vector<Node> tree_;
      std::vector<Terminal> terms;
      int terminal(double c0, double c1, int folder, const std::string & h) {
        Node n;
        n.type = Node::TERMINAL;
        n.terminal = int(terms.size());
        n.history = h;
        terms.push_back({c0, c1, folder});
        tree_.push_back(n);
        return int(tree_.size()) - 1;
      }
  };

  //=====================================================================================
  class LeducGame : public Game {
    public:
      LeducGame() {
        auto fold = [&](double c0, double c1, int folder, const std::string & h, int board) { return terminal(c0, c1, folder, board, h); };
        // Round 1, then a chance node for the public card, then round 2
        LimitRoundBuilder round1{tree_, 2.0, 2,
          [&](double c0, double c1, const std::string & h) {
            const int id = int(tree_.size());
            tree_.push_back(Node{});
            Node chance;
            chance.type = Node::CHANCE;
            chance.history = h + "/";
            for(int board = 0; board < 6; board++) {
              LimitRoundBuilder round2{tree_, 4.0, 2,
                [&, board](double d0, double d1, const std::string & h2) { return terminal(d0, d1, -1, board, h2); },
                [&, board](double d0, double d1, int folder, const std::string & h2) { return fold(d0, d1, folder, h2, board); }};
              chance.children.push_back(round2.build(0, c0, c1, 0, false, h + "/" + card_name(board) + "/"));
              chance.labels.push_back(card_name(board));
            }
            tree_[id] = chance;
            return id;
          },
          [&](double c0, double c1, int folder, const std::string & h) { return fold(c0, c1, folder, h, -1); }};
        round1.build(0, 1.0, 1.0, 0, false, "");
      }
      std::string name() const override { return "Leduc poker"; }
      const std::vector<Node> & tree() const override { return tree_; }
      int num_hands(int) const override { return 6; }
      std::string hand_name(int, int hand) const override { return card_name(hand); }

      void terminal_values(int t, int player, const double * opp, double * values) const override {
        const auto & T = terms[t];
        const double mine = player == 0 ? T.c0 : T.c1, theirs = player == 0 ? T.c1 : T.c0;
        // P(h0, h1) = 1/30; P(h0, h1, board) = 1/120 (all different cards)
        const double p = T.board < 0 ? 1.0 / 30 : 1.0 / 120;
        for(int h = 0; h < 6; h++) {
          values[h] = 0;
          if(h == T.board) continue;
          for(int o = 0; o < 6; o++) {
            if(o == h or o == T.board) continue;
            double u;
            if(T.folder >= 0) u = T.folder == player ? -mine : theirs;
            else {
              const int sh = strength(h, T.board), so = strength(o, T.board);
              u = sh > so ? theirs : (sh < so ? -mine : 0.0);
            }
            values[h] += opp[o] * u * p;
          }
        }
      }

    private:
      struct Terminal { double c0, c1; int folder; int board; };
      std::vector<Node> tree_;
      std::vector<Terminal> terms;
      static std::string card_name(int c) { return std::string{"JQK"[c / 2], "sh"[c % 2]}; }
      static int strength(int card, int board) { return card / 2 == board / 2 ? 10 + card / 2 : card / 2; }
      int terminal(double c0, double c1, int folder, int board, const std::string & h) {
        Node n;
        n.type = Node::TERMINAL;
        n.terminal = int(terms.size());
        n.history = h;
        terms.push_back({c0, c1, folder, board});
        tree_.push_back(n);
        return int(tree_.size()) - 1;
      }
  };
}

#endif
