// cfr_razz3: three-handed limit razz, solved with Monte Carlo CFR (RazzMultiMCCFR.h).
//
//   cfr_razz3 solve    [--minutes M | --iterations N] [--out razz3way.mccfr] [--resume] [--report 10000000] [--threads T]
//                      [--prune-after 5000000] [--prune-threshold -300] [--discount-interval 20000000 --discount-until -1]
//   cfr_razz3 selfplay [--strategy razz3way.mccfr] [--hands N] [--seed S]
//   cfr_razz3 play     [--strategy razz3way.mccfr] [--hands N] [--seed S]      you in seat 0 against two bots
//   cfr_razz3 match    --strategy a.mccfr --vs b.mccfr [--hands 2000000]      one seat a, two seats b, all seat orders
//   cfr_razz3 match    --strategy a.mccfr --vs callstation                     ... or against simple bots
//
// Stakes: --ante 0.2 --bring-in-amount 0.3 --small-bet 1 --big-bet 2 --cap 4. Amounts in small bets.
#include <chrono>
#include <functional>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>

#include "MCCFR.h"
#include "RazzMultiMCCFR.h"

using Game = RAZZ::Razz3Game;
using Solver = MCCFR::Solver<Game>;
using RAZZ::RANK_CHARS;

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
  std::string fmt(double x, int prec = 2) { std::ostringstream s; s << std::fixed << std::setprecision(prec) << x; return s.str(); }
  std::string card_string(int c) { return std::string{RANK_CHARS[c % 13], "shcd"[c / 13]}; }
  std::string action_name(char a) {
    switch(a) {
      case 'i': return "brings in"; case 'C': return "completes"; case 'k': return "checks"; case 'b': return "bets";
      case 'c': return "calls"; case 'f': return "folds"; case 'r': return "raises";
    }
    return "?";
  }
  int sample(const double * p, int na, std::mt19937_64 & rng) {
    double x = double(rng() >> 11) * 0x1.0p-53;
    for(int a = 0; a < na; a++) { x -= p[a]; if(x < 0) return a; }
    return na - 1;
  }

  // A policy: fills the probabilities of the actions in state s
  using Policy = std::function<void(const Game::State &, int, double *)>;
  Policy from_solver(const Game & g, const Solver & s) { return [&g, &s](const Game::State & st, int na, double * out) { s.average_strategy(g.infoset(st), na, out); }; }
  // Simple bots for comparison
  Policy simple_bot(const Game & g, const std::string & kind) {
    return [&g, kind](const Game::State & st, int na, double * out) {
      const std::string acts = g.game().actions(st);
      std::fill(out, out + na, 0.0);
      auto pick = [&](const std::string & prefs) { for(char c : prefs) { auto k = acts.find(c); if(k != std::string::npos) { out[k] = 1; return; } } out[0] = 1; };
      if(kind == "callstation") pick("cki");
      else if(kind == "random") std::fill(out, out + na, 1.0 / na);
      else throw std::runtime_error("Unknown bot " + kind + " (callstation or random)");
    };
  }

  void show(const Game & g, const Game::State & s, int human) {
    for(int seat = 0; seat < 3; seat++) {
      std::cout << "    " << (seat == human ? "You   " : (human < 0 ? "Seat " : "Bot  ") + std::to_string(seat)) << (s.in(seat) ? "  " : "  (folded) ");
      // a person sees only their own down cards (and the others' at a showdown); self-play shows everything
      const bool hidden = human >= 0 and seat != human and not (g.is_terminal(s) and s.active() > 1 and s.in(seat));
      std::cout << "(" << (hidden ? "-- --" : card_string(s.card[seat][0]) + " " + card_string(s.card[seat][1])) << ")";
      for(int k = 2; k < 2 + RAZZ::RazzMultiGame::upcards(std::min(s.street, 7)); k++) std::cout << " " << card_string(s.card[seat][k]);
      if(s.street >= 7) std::cout << " (" << (hidden ? "--" : card_string(s.card[seat][6])) << ")";
      std::cout << "   in: " << fmt(s.c[seat]) << "\n";
    }
  }
}

int main(int argc, char ** argv) {
  if(argc < 2) {
    std::cerr << "Usage:\n"
                 "  cfr_razz3 solve    [--minutes M | --iterations N] [--out razz3way.mccfr] [--resume] [--threads T]\n"
                 "                     [--prune-after 5000000] [--discount-interval 20000000 --discount-until -1]\n"
                 "  cfr_razz3 selfplay [--strategy razz3way.mccfr] [--hands N]\n"
                 "  cfr_razz3 play     [--strategy razz3way.mccfr] [--hands N]\n"
                 "  cfr_razz3 match    --strategy a.mccfr --vs b.mccfr|callstation|random [--hands 2000000]\n";
    return 1;
  }
  try {
    const std::string cmd = argv[1];
    const auto opt = parse(argc, argv);
    RAZZ::RazzFullParams params;
    params.ante = std::stod(get(opt, "ante", "0.2"));
    params.bring_in = std::stod(get(opt, "bring-in-amount", "0.3"));
    params.small_bet = std::stod(get(opt, "small-bet", "1"));
    params.big_bet = std::stod(get(opt, "big-bet", "2"));
    params.cap = std::stoi(get(opt, "cap", "4"));
    const auto equity4 = RAZZ::EquityTable4v2::LoadOrCompute(get(opt, "equity4", "data/razz4_equity.bin"));
    const auto late = RAZZ::LateEquityTable::LoadOrCompute(get(opt, "late-equity", "data/razz_late_equity.bin"));
    Game game(params, equity4, late);
    const int threads = std::stoi(get(opt, "threads", "0"));
    const std::string file = get(opt, cmd == "solve" ? "out" : "strategy", "razz3way.mccfr");
    std::mt19937_64 rng(std::stoull(get(opt, "seed", std::to_string(std::random_device{}()))));

    if(cmd == "solve") {
      Solver solver(game);
      if(opt.count("resume")) { solver.load(file); std::cout << "Resuming from " << file << " (" << solver.iterations() << " iterations)\n"; }
      solver.prune_after = std::stoll(get(opt, "prune-after", "5000000"));
      solver.prune_threshold = std::stof(get(opt, "prune-threshold", "-300"));
      solver.discount_interval = std::stoll(get(opt, "discount-interval", "20000000"));
      solver.discount_until = std::stoll(get(opt, "discount-until", "-1"));
      const int64_t iterations = std::stoll(get(opt, "iterations", "1000000000000"));
      const double minutes = std::stod(get(opt, "minutes", "0"));
      const int64_t report = std::stoll(get(opt, "report", "10000000"));
      if(minutes <= 0 and not opt.count("iterations")) throw std::runtime_error("give --minutes or --iterations");
      std::cout << game.name() << ": " << game.num_infosets() << " information sets\n" << std::flush;
      double seconds = 0;
      for(int64_t done = 0; done < iterations and (minutes <= 0 or seconds < 60 * minutes); ) {
        const int64_t step = std::min(report, iterations - done);
        const auto t0 = std::chrono::steady_clock::now();
        solver.iterate(step, threads);
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        done += step;
        std::cout << "  iteration " << std::setw(11) << solver.iterations() << ": " << fmt(seconds, 0) << " s of training ("
                  << fmt(double(done) / seconds / 1000, 0) << "k iterations/s)\n" << std::flush;
        solver.save(file);
      }
      std::cout << "Saved the strategy to " << file << "\n";
    }
    else if(cmd == "match") {
      // One seat plays `file`, the other two play `vs`; every seat order, the same deals for each
      Solver a(game);
      a.load(file);
      const std::string vs = get(opt, "vs", "");
      Solver b(game);
      Policy pa = from_solver(game, a), pb;
      if(vs == "callstation" or vs == "random") pb = simple_bot(game, vs);
      else { b.load(vs); pb = from_solver(game, b); }
      const int64_t hands = std::stoll(get(opt, "hands", "2000000"));
      double sum = 0, sum2 = 0;
      for(int64_t h = 0; h < hands; h++) {
        const auto deal = game.deal(rng);
        double total = 0;
        for(int seat = 0; seat < 3; seat++) {   // `file` in each seat in turn, on the same cards
          auto s = deal;
          std::mt19937_64 r2(rng());
          double st[8];
          while(not game.is_terminal(s)) {
            const int pl = game.current_player(s), na = game.num_actions(s);
            (pl == seat ? pa : pb)(s, na, st);
            game.apply(s, sample(st, na, r2));
          }
          total += game.utility(s, seat);
        }
        sum += total / 3; sum2 += total * total / 9;
      }
      const double mean = sum / double(hands), err = std::sqrt(std::max(0.0, sum2 / double(hands) - mean * mean) / double(hands));
      std::cout << file << " in one seat, " << vs << " in two (" << hands << " deals x 3 seats):\n  " << (mean >= 0 ? "+" : "") << fmt(mean, 4)
                << " +- " << fmt(err, 4) << " small bets per hand for " << file << "\n";
    }
    else if(cmd == "selfplay" or cmd == "play") {
      Solver solver(game);
      solver.load(file);
      const Policy bot = from_solver(game, solver);
      const int hands = std::stoi(get(opt, "hands", "5")), human = cmd == "play" ? 0 : -1;
      double total = 0;
      for(int h = 1; h <= hands; h++) {
        auto s = game.deal(rng);
        std::cout << "\n=== Hand " << h << " ===\n";
        int street = 0;
        while(not game.is_terminal(s)) {
          if(s.street != street) { street = s.street; std::cout << (street == 3 ? "Third" : street == 4 ? "Fourth" : street == 5 ? "Fifth" : street == 6 ? "Sixth" : "Seventh") << " street:\n"; show(game, s, human); }
          const int pl = game.current_player(s), na = game.num_actions(s);
          const std::string acts = game.game().actions(s);
          int a;
          if(pl == human) {
            std::cout << "  Your action:";
            for(int k = 0; k < na; k++) std::cout << "  " << k + 1 << ") " << action_name(acts[size_t(k)]);
            std::cout << "  > " << std::flush;
            std::string line;
            if(not std::getline(std::cin, line)) return 0;
            a = std::atoi(line.c_str()) - 1;
            if(a < 0 or a >= na) continue;
          } else {
            double st[8];
            bot(s, na, st);
            a = sample(st, na, rng);
            std::cout << "  " << (human < 0 ? "Seat " + std::to_string(pl) : "Bot " + std::to_string(pl)) << " " << action_name(acts[size_t(a)]) << "\n";
          }
          game.apply(s, a);
        }
        std::cout << "Result:\n";
        show(game, s, human);
        for(int seat = 0; seat < 3; seat++) std::cout << "    seat " << seat << ": " << (game.utility(s, seat) >= 0 ? "+" : "") << fmt(game.utility(s, seat)) << "\n";
        total += game.utility(s, 0);
      }
      std::cout << "Seat 0 total: " << (total >= 0 ? "+" : "") << fmt(total) << "\n";
    }
    else throw std::runtime_error("Unknown command " + cmd + " (solve, selfplay, play or match)");
  } catch(std::exception & e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
