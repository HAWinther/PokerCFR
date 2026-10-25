// cfr_razz: solve, inspect and play heads-up limit razz (third street, the rest settled by equity) with CFR.
//
//   cfr_razz solve    [--iterations N] [--out razz3.cfr] [--resume] [--report K] [game options]
//   cfr_razz evaluate [--strategy razz3.cfr] [game options]
//   cfr_razz query    [--strategy razz3.cfr] --up 2 --opp-up K [--down A3] [--node "bring-in complete"] [--bring-in me|opp]
//   cfr_razz play     [--strategy razz3.cfr] [--hands N] [--seed S]
//
// Game options: --ante 0.2 --bring-in 0.3 --small-bet 1 --cap 4 --equity data/razz3_equity.bin
// All amounts are in small bets. The strategy file remembers the game options and is refused for others.
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "CFR.h"
#include "RazzCFR.h"

using RAZZ::RANK_CHARS;

namespace {

  std::map<std::string, std::string> parse(int argc, char ** argv, int start, const std::vector<std::string> & flags) {
    std::map<std::string, std::string> opt;
    for(int i = start; i < argc; i++) {
      std::string a = argv[i];
      if(a.rfind("--", 0) != 0) throw std::runtime_error("Unexpected argument " + a);
      a = a.substr(2);
      bool is_flag = false;
      for(auto & f : flags) is_flag = is_flag or f == a;
      if(is_flag) { opt[a] = "1"; continue; }
      if(i + 1 >= argc) throw std::runtime_error("Missing value for --" + a);
      opt[a] = argv[++i];
    }
    return opt;
  }

  int rank_of(char c) {
    const std::string ranks = RANK_CHARS;
    auto i = ranks.find(char(std::toupper(c)));
    if(c == 't') i = ranks.find('T');
    if(i == std::string::npos) throw std::runtime_error(std::string("Unknown rank ") + c);
    return int(i);
  }

  std::string get(const std::map<std::string, std::string> & o, const std::string & k, const std::string & def) {
    auto it = o.find(k);
    return it == o.end() ? def : it->second;
  }

  RAZZ::RazzParams params_from(const std::map<std::string, std::string> & o) {
    RAZZ::RazzParams p;
    p.ante = std::stod(get(o, "ante", "0.2"));
    p.bring_in = std::stod(get(o, "bring-in", "0.3"));
    p.small_bet = std::stod(get(o, "small-bet", "1"));
    p.cap = std::stoi(get(o, "cap", "4"));
    return p;
  }

  std::string fmt(double x, int prec = 2) { std::ostringstream s; s << std::fixed << std::setprecision(prec) << x; return s.str(); }

  // Prints the strategy of `hand` (player 0) at all its decision nodes below `node`. `reach` is the probability
  // that the strategy itself leads here; decisions it never reaches are marked.
  void print_hand_strategy(const RAZZ::ThirdStreetGame & g, const CFR::Solver & s, int node, int hand, const std::string & prefix, double reach = 1.0) {
    const auto & n = g.tree()[node];
    if(n.type != CFR::Node::DECISION) return;
    std::vector<double> st(n.children.size(), 1.0);
    if(n.player == 0) {
      st = s.average_strategy(node, s.bucket_of(node, hand));
      std::string h = n.history.substr(n.history.find(';') + 1);
      std::cout << prefix << (h.empty() ? " (first to act)" : h) << ":";
      for(size_t a = 0; a < st.size(); a++) std::cout << "  " << n.labels[a] << " " << fmt(100 * st[a], 0) << "%";
      if(reach < 1e-3) std::cout << "   (not reached: this hand does not play to this point)";
      std::cout << "\n";
    }
    for(size_t a = 0; a < n.children.size(); a++) print_hand_strategy(g, s, n.children[a], hand, prefix, reach * st[a]);
  }

  int sample(const std::vector<double> & p, std::mt19937_64 & rng) {
    std::uniform_real_distribution<double> u(0, 1);
    double x = u(rng), acc = 0;
    for(size_t a = 0; a < p.size(); a++) { acc += p[a]; if(x < acc) return int(a); }
    return int(p.size()) - 1;
  }
}

int main(int argc, char ** argv) {
  if(argc < 2) {
    std::cerr << "Usage:\n"
                 "  cfr_razz solve    [--iterations N] [--out razz3.cfr] [--resume] [--report K] [game options]\n"
                 "  cfr_razz evaluate [--strategy razz3.cfr] [game options]\n"
                 "  cfr_razz query    [--strategy razz3.cfr] --up 2 --opp-up K [--down A3] [--node \"bring-in complete\"] [--bring-in me|opp]\n"
                 "  cfr_razz play     [--strategy razz3.cfr] [--hands N] [--seed S]\n"
                 "Game options: --ante 0.2 --bring-in 0.3 --small-bet 1 --cap 4 --equity data/razz3_equity.bin\n";
    return 1;
  }
  try {
    const std::string cmd = argv[1];
    const auto opt = parse(argc, argv, 2, {"resume"});
    const auto params = params_from(opt);
    const auto equity = RAZZ::EquityTable3::LoadOrCompute(get(opt, "equity", "data/razz3_equity.bin"));
    RAZZ::ThirdStreetGame game(params, equity);
    CFR::Solver solver(game);
    const std::string file = get(opt, cmd == "solve" ? "out" : "strategy", "razz3.cfr");

    //=================================================================
    if(cmd == "solve") {
      if(opt.count("resume")) { solver.load(file); std::cout << "Resuming from " << file << " (" << solver.iterations() << " iterations)\n"; }
      const int iterations = std::stoi(get(opt, "iterations", "1000"));
      const int report = std::stoi(get(opt, "report", "100"));
      std::cout << game.name() << ": " << game.tree().size() << " public nodes, " << game.num_hands(0) << " hands per player\n";
      const auto start = std::chrono::steady_clock::now();
      for(int done = 0; done < iterations; ) {
        const int step = std::min(report, iterations - done);
        solver.iterate(step);
        done += step;
        const auto e = solver.exploitability();
        std::cout << "  iteration " << std::setw(6) << solver.iterations() << ": exploitability " << fmt(1000 * e.exploitability, 3)
                  << " milli-small-bets per hand, value for P0 " << fmt(e.value, 5) << ", "
                  << fmt(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), 1) << " s\n";
      }
      solver.save(file);
      std::cout << "Saved the strategy to " << file << "\n";
    }
    //=================================================================
    else if(cmd == "evaluate") {
      solver.load(file);
      const auto e = solver.exploitability();
      std::cout << game.name() << "\n  " << solver.iterations() << " iterations\n"
                << "  value for P0:          " << fmt(e.value, 5) << " small bets per hand (0 at equilibrium: the game is symmetric)\n"
                << "  best response P0 / P1: " << fmt(e.best_response[0], 5) << " / " << fmt(e.best_response[1], 5) << "\n"
                << "  exploitability:        " << fmt(1000 * e.exploitability, 3) << " milli-small-bets per hand\n";
    }
    //=================================================================
    else if(cmd == "query") {
      solver.load(file);
      if(not opt.count("up") or not opt.count("opp-up")) throw std::runtime_error("query needs --up and --opp-up");
      const int up = rank_of(get(opt, "up", "")[0]), opp_up = rank_of(get(opt, "opp-up", "")[0]);
      const int bring_in = get(opt, "bring-in", up > opp_up ? "me" : "opp") == "me" ? 0 : 1;
      int node = game.upcard_node(up, opp_up, bring_in);
      std::cout << game.name() << "\nYou: up " << RANK_CHARS[up] << ", opponent up " << RANK_CHARS[opp_up]
                << (bring_in == 0 ? ", you bring in" : ", the opponent brings in") << "\n";
      if(opt.count("down")) {
        const std::string d = get(opt, "down", "");
        if(d.size() != 2) throw std::runtime_error("--down needs two ranks, e.g. A3");
        const int hand = game.hand_index(rank_of(d[0]), rank_of(d[1]));
        std::cout << "Down cards " << game.hand_name(0, hand) << ": every decision you can face\n";
        print_hand_strategy(game, solver, node, hand, "  ");
      } else {
        // The whole range at one node, given by the actions so far
        std::istringstream actions(get(opt, "node", ""));
        std::string a;
        while(actions >> a) {
          const auto & n = game.tree()[node];
          int child = -1;
          for(size_t k = 0; k < n.labels.size(); k++) if(n.labels[k] == a) child = n.children[k];
          if(child < 0) throw std::runtime_error("Action '" + a + "' is not possible here");
          node = child;
        }
        const auto & n = game.tree()[node];
        if(n.type != CFR::Node::DECISION or n.player != 0)
          throw std::runtime_error("After those actions it is not your decision; give the actions so far, e.g. --node \"bring-in\"");
        std::cout << "Your strategy after:" << n.history.substr(n.history.find(';') + 1) << "\n  hand ";
        for(auto & l : n.labels) std::cout << std::setw(10) << l;
        std::cout << "\n";
        for(int h = 0; h < game.num_hands(0); h++) {
          bool possible = false;
          for(int o = 0; o < game.num_hands(1); o++) possible = possible or game.deal_probability(up, opp_up, h, o) > 0;
          if(not possible) continue;
          auto st = solver.average_strategy(node, solver.bucket_of(node, h));
          std::cout << "  " << game.hand_name(0, h) << "  ";
          for(double x : st) std::cout << std::setw(9) << fmt(100 * x, 0) << "%";
          std::cout << "\n";
        }
      }
    }
    //=================================================================
    else if(cmd == "play") {
      solver.load(file);
      const int hands = std::stoi(get(opt, "hands", "10"));
      std::mt19937_64 rng(std::stoull(get(opt, "seed", std::to_string(std::random_device{}()))));
      double total = 0, total_ev = 0;
      std::cout << game.name() << "\nYou are P0, the bot plays the CFR strategy. Amounts in small bets.\n";
      for(int hand_no = 1; hand_no <= hands; hand_no++) {
        // Deal real cards (suits only for display)
        std::vector<int> deck(52);
        for(int i = 0; i < 52; i++) deck[i] = i;
        std::shuffle(deck.begin(), deck.end(), rng);
        auto rank = [](int c) { return c % 13; };
        auto card = [&](int c) { return std::string{RANK_CHARS[rank(c)], "shdc"[c / 13]}; };
        const int d0a = deck[0], d0b = deck[1], u0 = deck[2], d1a = deck[3], d1b = deck[4], u1 = deck[5];
        int bring_in = rank(u0) > rank(u1) ? 0 : (rank(u0) < rank(u1) ? 1 : (u0 / 13 < u1 / 13 ? 0 : 1));
        int node = game.upcard_node(rank(u0), rank(u1), bring_in);
        const int h0 = game.hand_index(rank(d0a), rank(d0b)), h1 = game.hand_index(rank(d1a), rank(d1b));
        std::cout << "\n=== Hand " << hand_no << " ===\nYou: (" << card(d0a) << " " << card(d0b) << ") " << card(u0)
                  << "    Bot: (-- --) " << card(u1) << "    " << (bring_in == 0 ? "You bring in" : "The bot brings in") << "\n";
        while(game.tree()[node].type == CFR::Node::DECISION) {
          const auto & n = game.tree()[node];
          int a;
          if(n.player == 0) {
            std::cout << "Your action:";
            for(size_t k = 0; k < n.labels.size(); k++) std::cout << "  " << k + 1 << ") " << n.labels[k];
            std::cout << "  > " << std::flush;
            std::string line;
            if(not std::getline(std::cin, line)) { std::cout << "\n"; return 0; }
            a = std::atoi(line.c_str()) - 1;
            if(a < 0 or a >= int(n.labels.size())) { std::cout << "Choose 1-" << n.labels.size() << "\n"; continue; }
          } else {
            a = sample(solver.average_strategy(node, solver.bucket_of(node, h1)), rng);
            std::cout << "Bot: " << n.labels[a] << "\n";
          }
          node = n.children[a];
        }
        // How did it end?
        const auto info = game.terminal_info(game.tree()[node].terminal);
        const double c[2] = {info.c0, info.c1};
        const int folder = info.folder;
        const bool fold = folder >= 0;
        const double eq = game.equity(rank(u0), rank(u1), h0, h1);
        double result, ev;
        if(fold) {
          result = folder == 0 ? -c[0] : c[1];
          ev = result;
          std::cout << (folder == 0 ? "You fold" : "The bot folds") << ": " << (result >= 0 ? "+" : "") << fmt(result) << "\n";
        } else {
          std::vector<int> b7{d1a, d1b, u1}, y7{d0a, d0b, u0};
          for(int k = 0; k < 4; k++) { y7.push_back(deck[6 + k]); b7.push_back(deck[10 + k]); }
          std::vector<CARDS::Card> cy, cb;
          for(int x : y7) cy.push_back(CARDS::Card(rank(x), x / 13));
          for(int x : b7) cb.push_back(CARDS::Card(rank(x), x / 13));
          auto ry = EVALUATORS::A5Lowball::ComputeRankingA5Lowball(cy.data(), 7), rb = EVALUATORS::A5Lowball::ComputeRankingA5Lowball(cb.data(), 7);
          std::cout << "Showdown after third street (the rest is dealt without betting):\n  You: ";
          for(int x : y7) std::cout << card(x) << " ";
          std::cout << "  -> " << EVALUATORS::A5Lowball::HandEvaluationToStringA5Lowball(ry) << "\n  Bot: ";
          for(int x : b7) std::cout << card(x) << " ";
          std::cout << "  -> " << EVALUATORS::A5Lowball::HandEvaluationToStringA5Lowball(rb) << "\n";
          result = ry < rb ? c[1] : (ry > rb ? -c[0] : 0.0);
          ev = (c[0] + c[1]) * eq - c[0];
          std::cout << "  " << (ry < rb ? "You win " : (ry > rb ? "The bot wins " : "Split ")) << "(" << (result >= 0 ? "+" : "") << fmt(result)
                    << "; your equity was " << fmt(100 * eq, 1) << "%, EV " << (ev >= 0 ? "+" : "") << fmt(ev) << ")\n";
        }
        total += result;
        total_ev += ev;
        std::cout << "Total after " << hand_no << " hands: " << (total >= 0 ? "+" : "") << fmt(total) << " (EV " << (total_ev >= 0 ? "+" : "") << fmt(total_ev) << ")\n";
      }
    }
    else throw std::runtime_error("Unknown command " + cmd + " (solve, evaluate, query or play)");
  } catch(std::exception & e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
