// cfr_razz34: heads-up limit razz with betting on 3rd and 4th street (5th-7th dealt out), solved with Monte Carlo CFR.
//
//   cfr_razz34 solve    [--iterations 50000000] [--out razz34.mccfr] [--resume] [--report 10000000] [--threads T]
//   cfr_razz34 evaluate [--strategy razz34.mccfr] [--br-iterations 20000000] [--deals 2000000]
//   cfr_razz34 query    [--strategy razz34.mccfr] --down A3 --up 2 --opp-up K [--bring-in me|opp]
//                       [--third "i C c"] [--fourth-card 5 --opp-fourth-card Q]
//   cfr_razz34 play     [--strategy razz34.mccfr] [--hands N] [--seed S]
//
// Game options: --ante 0.2 --bring-in-amount 0.3 --small-bet 1 --cap 4 --buckets 20 --equity data/razz4_equity.bin
// Actions: i bring-in, C complete, k check, b bet, c call, f fold, r raise. Amounts are in small bets.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "MCCFR.h"
#include "RazzMCCFR.h"

using RAZZ::RANK_CHARS;
using Game = RAZZ::RazzThirdFourthGame;
using Solver = MCCFR::Solver<Game>;

namespace {
  std::string get(const std::map<std::string, std::string> & o, const std::string & k, const std::string & def) {
    auto it = o.find(k);
    return it == o.end() ? def : it->second;
  }
  std::map<std::string, std::string> parse(int argc, char ** argv) {
    std::map<std::string, std::string> opt;
    for(int i = 2; i < argc; i++) {
      std::string a = argv[i];
      if(a.rfind("--", 0) != 0) throw std::runtime_error("Unexpected argument " + a);
      a = a.substr(2);
      if(a == "resume") { opt[a] = "1"; continue; }
      if(i + 1 >= argc) throw std::runtime_error("Missing value for --" + a);
      opt[a] = argv[++i];
    }
    return opt;
  }
  int rank_of(char c) {
    const std::string ranks = RANK_CHARS;
    auto i = ranks.find(char(std::toupper(c)));
    if(i == std::string::npos) throw std::runtime_error(std::string("Unknown rank ") + c);
    return int(i);
  }
  std::string fmt(double x, int prec = 2) { std::ostringstream s; s << std::fixed << std::setprecision(prec) << x; return s.str(); }
  std::string action_name(char a) {
    switch(a) {
      case 'i': return "bring-in"; case 'C': return "complete"; case 'k': return "check"; case 'b': return "bet";
      case 'c': return "call"; case 'f': return "fold"; case 'r': return "raise";
    }
    return "?";
  }
  std::string card_string(int c) { return std::string{RANK_CHARS[c % 13], "shcd"[c / 13]}; }

  // A state with the given ranks for the player (P0) and the opponent's visible cards; other cards are filled in.
  // Suits are chosen so that the bring-in goes to `bring_in` when the upcards have the same rank.
  Game::State make_state(const Game & g, int d1, int d2, int up, int oup, int bring_in, int up4, int oup4) {
    std::vector<int> taken;
    auto take = [&](int r, int preferred_suit = -1) {
      for(int k = 0; k < 4; k++) {
        const int suit = preferred_suit >= 0 ? (preferred_suit + k) % 4 : k;
        const int c = suit * 13 + r;
        if(std::find(taken.begin(), taken.end(), c) == taken.end()) { taken.push_back(c); return c; }
      }
      throw std::runtime_error(std::string("More than four ") + RANK_CHARS[r] + "s");
    };
    Game::State s;
    // Upcards first so that ties can be decided by suit (spades > hearts > diamonds > clubs): suits s=0 h=1 c=2 d=3
    int cu, cou;
    if(up == oup) { cu = take(up, bring_in == 0 ? 0 : 2); cou = take(oup, bring_in == 0 ? 2 : 0); }
    else { cu = take(up); cou = take(oup); }
    s.card[2] = uint8_t(cu); s.card[5] = uint8_t(cou);
    s.card[0] = uint8_t(take(d1)); s.card[1] = uint8_t(take(d2));
    s.card[6] = uint8_t(up4 >= 0 ? take(up4) : 0); s.card[7] = uint8_t(oup4 >= 0 ? take(oup4) : 0);
    // opponent's down cards and the run-outs: any other cards
    int next = 0;
    auto other = [&]() { while(std::find(taken.begin(), taken.end(), next) != taken.end()) next++; taken.push_back(next); return next; };
    s.card[3] = uint8_t(other()); s.card[4] = uint8_t(other());
    if(up4 < 0) s.card[6] = uint8_t(other());
    if(oup4 < 0) s.card[7] = uint8_t(other());
    for(int k = 8; k < 14; k++) s.card[k] = uint8_t(other());
    g.start(s);
    return s;
  }

  int apply_char(const Game & g, Game::State & s, char a) {
    for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == a) { g.apply(s, k); return k; }
    throw std::runtime_error(std::string("Action '") + a + "' (" + action_name(a) + ") is not possible here");
  }

  // Prints P0's strategy at every decision of the current street reachable from s
  void print_street(const Game & g, const Solver & solver, const Game::State & s, const std::string & seq, int street, double reach) {
    if(g.is_terminal(s) or s.street != street) return;
    const int na = g.num_actions(s);
    std::vector<double> st(na, 1.0);
    if(g.current_player(s) == 0) {
      st = solver.average_strategy(g.infoset(s), na);
      std::cout << "    " << std::left << std::setw(22) << (seq.empty() ? "(first action)" : seq) << std::right;
      for(int a = 0; a < na; a++) std::cout << "  " << action_name(g.action_char(s, a)) << " " << fmt(100 * st[a], 0) << "%";
      if(solver.visits(g.infoset(s)) == 0) std::cout << "   (never visited in training)";
      else if(reach < 1e-3) std::cout << "   (not reached with this hand)";
      std::cout << "\n";
    }
    for(int a = 0; a < na; a++) {
      Game::State c = s;
      g.apply(c, a);
      print_street(g, solver, c, seq + (seq.empty() ? "" : " ") + action_name(g.action_char(s, a)), street, reach * st[a]);
    }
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
                 "  cfr_razz34 solve    [--iterations 50000000] [--out razz34.mccfr] [--resume] [--report 10000000] [--threads T]\n"
                 "  cfr_razz34 evaluate [--strategy razz34.mccfr] [--br-iterations 20000000] [--deals 2000000]\n"
                 "  cfr_razz34 query    [--strategy razz34.mccfr] --down A3 --up 2 --opp-up K [--bring-in me|opp]\n"
                 "                      [--third \"i C c\"] [--fourth-card 5 --opp-fourth-card Q]\n"
                 "  cfr_razz34 play     [--strategy razz34.mccfr] [--hands N] [--seed S]\n"
                 "Game options: --ante 0.2 --bring-in-amount 0.3 --small-bet 1 --cap 4 --buckets 20 --equity data/razz4_equity.bin\n"
                 "Actions: i bring-in, C complete, k check, b bet, c call, f fold, r raise\n";
    return 1;
  }
  try {
    const std::string cmd = argv[1];
    const auto opt = parse(argc, argv);
    RAZZ::RazzParams params;
    params.ante = std::stod(get(opt, "ante", "0.2"));
    params.bring_in = std::stod(get(opt, "bring-in-amount", "0.3"));
    params.small_bet = std::stod(get(opt, "small-bet", "1"));
    params.cap = std::stoi(get(opt, "cap", "4"));
    const auto equity = RAZZ::EquityTable4v2::LoadOrCompute(get(opt, "equity", "data/razz4_equity.bin"));
    Game game(params, equity, std::stoi(get(opt, "buckets", "20")));
    Solver solver(game);
    const int threads = std::stoi(get(opt, "threads", "0"));
    const std::string file = get(opt, cmd == "solve" ? "out" : "strategy", "razz34.mccfr");

    if(cmd == "solve") {
      if(opt.count("resume")) { solver.load(file); std::cout << "Resuming from " << file << " (" << solver.iterations() << " iterations)\n"; }
      const int64_t iterations = std::stoll(get(opt, "iterations", "50000000"));
      const int64_t report = std::stoll(get(opt, "report", "10000000"));
      std::cout << game.name() << ": " << game.num_infosets() << " information sets\n";
      const auto start = std::chrono::steady_clock::now();
      for(int64_t done = 0; done < iterations; ) {
        const int64_t step = std::min(report, iterations - done);
        solver.iterate(step, threads);
        done += step;
        auto [v, e] = Solver::evaluate(game, solver, solver, 200000, threads, 3);
        std::cout << "  iteration " << std::setw(11) << solver.iterations() << ": self-play value for P0 " << fmt(v, 4) << " +- " << fmt(e, 4)
                  << ", " << fmt(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), 0) << " s\n" << std::flush;
        solver.save(file);
      }
      std::cout << "Saved the strategy to " << file << "\n";
    }
    else if(cmd == "evaluate") {
      solver.load(file);
      const int64_t brn = std::stoll(get(opt, "br-iterations", "20000000")), deals = std::stoll(get(opt, "deals", "2000000"));
      std::cout << game.name() << "\n  " << solver.iterations() << " iterations\n  training best responses (" << brn << " iterations each) ...\n" << std::flush;
      const auto e = solver.approximate_exploitability(brn, deals, threads, 7);
      std::cout << "  self-play value for P0:   " << fmt(e.value, 4) << " +- " << fmt(e.value_error, 4) << " small bets per hand (about 0: the game is symmetric)\n"
                << "  best response gain vs P1: " << fmt(e.gain_vs_p1, 4) << "\n"
                << "  best response gain vs P0: " << fmt(e.gain_vs_p0, 4) << "\n"
                << "  exploitability >=         " << fmt(e.lower_bound(), 4) << " small bets per hand"
                << " (a lower bound: the best responses are trained by sampling and use the same card abstraction)\n";
    }
    else if(cmd == "query") {
      solver.load(file);
      for(const char * k : {"down", "up", "opp-up"}) if(not opt.count(k)) throw std::runtime_error(std::string("query needs --") + k);
      const std::string down = get(opt, "down", "");
      if(down.size() != 2) throw std::runtime_error("--down needs two ranks, e.g. A3");
      const int d1 = rank_of(down[0]), d2 = rank_of(down[1]), up = rank_of(get(opt, "up", "")[0]), oup = rank_of(get(opt, "opp-up", "")[0]);
      const int bring_in = up != oup ? (up > oup ? 0 : 1) : (get(opt, "bring-in", "me") == "me" ? 0 : 1);
      const bool fourth = opt.count("fourth-card") and opt.count("opp-fourth-card");
      const int up4 = fourth ? rank_of(get(opt, "fourth-card", "")[0]) : -1, oup4 = fourth ? rank_of(get(opt, "opp-fourth-card", "")[0]) : -1;
      Game::State s = make_state(game, d1, d2, up, oup, bring_in, up4, oup4);
      std::cout << game.name() << "\nYou: (" << RANK_CHARS[d1] << RANK_CHARS[d2] << ") " << RANK_CHARS[up] << "   Opponent: " << RANK_CHARS[oup]
                << "   " << (s.bring_in == 0 ? "you bring in" : "the opponent brings in") << "\n";
      if(not opt.count("third")) {
        std::cout << "  Third street (exact information sets):\n";
        print_street(game, solver, s, "", 3, 1.0);
      } else {
        std::istringstream acts(get(opt, "third", ""));
        std::string a;
        std::string seq;
        while(acts >> a) { apply_char(game, s, a[0]); seq += (seq.empty() ? "" : " ") + action_name(a[0]); }
        if(s.street != 4) throw std::runtime_error("--third must be a complete third-street line that continues to 4th street, e.g. \"i c\" or \"C r c\"");
        if(not fourth) throw std::runtime_error("give --fourth-card and --opp-fourth-card for 4th street");
        std::cout << "  Third street: " << seq << "\n  Fourth street: you " << RANK_CHARS[up] << RANK_CHARS[up4] << " vs " << RANK_CHARS[oup] << RANK_CHARS[oup4]
                  << ", " << (s.first == 0 ? "you act first" : "the opponent acts first") << " (abstracted information sets)\n";
        print_street(game, solver, s, "", 4, 1.0);
      }
    }
    else if(cmd == "play") {
      solver.load(file);
      const int hands = std::stoi(get(opt, "hands", "10"));
      std::mt19937_64 rng(std::stoull(get(opt, "seed", std::to_string(std::random_device{}()))));
      double total = 0;
      std::cout << game.name() << "\nYou are P0, the bot plays the MCCFR strategy. Amounts in small bets.\n";
      for(int hand = 1; hand <= hands; hand++) {
        Game::State s = game.deal(rng);
        std::cout << "\n=== Hand " << hand << " ===\n";
        int street = 0;
        while(not game.is_terminal(s)) {
          if(s.street != street) {
            street = s.street;
            std::cout << (street == 3 ? "Third street" : "Fourth street") << ":  You: (" << card_string(s.card[0]) << " " << card_string(s.card[1]) << ") "
                      << card_string(s.card[2]) << (street == 4 ? " " + card_string(s.card[6]) : "") << "    Bot: (-- --) " << card_string(s.card[5])
                      << (street == 4 ? " " + card_string(s.card[7]) : "") << "    pot " << fmt(s.c[0] + s.c[1]) << "\n";
          }
          const int na = game.num_actions(s);
          int a;
          if(game.current_player(s) == 0) {
            std::cout << "  Your action:";
            for(int k = 0; k < na; k++) std::cout << "  " << k + 1 << ") " << action_name(game.action_char(s, k));
            std::cout << "  > " << std::flush;
            std::string line;
            if(not std::getline(std::cin, line)) { std::cout << "\n"; return 0; }
            a = std::atoi(line.c_str()) - 1;
            if(a < 0 or a >= na) { std::cout << "  Choose 1-" << na << "\n"; continue; }
          } else {
            a = sample(solver.average_strategy(game.infoset(s), na), rng);
            std::cout << "  Bot: " << action_name(game.action_char(s, a)) << "\n";
          }
          game.apply(s, a);
        }
        const double u = game.utility(s, 0);
        if(s.folder >= 0) std::cout << (s.folder == 0 ? "You fold" : "The bot folds") << ": " << (u >= 0 ? "+" : "") << fmt(u) << "\n";
        else {
          std::cout << "Showdown (5th-7th dealt without betting):\n  You: ";
          for(int k : {0, 1, 2, 6, 8, 9, 10}) std::cout << card_string(s.card[k]) << " ";
          std::cout << "\n  Bot: ";
          for(int k : {3, 4, 5, 7, 11, 12, 13}) std::cout << card_string(s.card[k]) << " ";
          std::cout << "\n  " << (u > 0 ? "You win " : (u < 0 ? "The bot wins " : "Split ")) << "(" << (u >= 0 ? "+" : "") << fmt(u) << ")\n";
        }
        total += u;
        std::cout << "Total after " << hand << " hands: " << (total >= 0 ? "+" : "") << fmt(total) << "\n";
      }
    }
    else throw std::runtime_error("Unknown command " + cmd + " (solve, evaluate, query or play)");
  } catch(std::exception & e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
