// The razz game and its information sets, exactly as RazzFullMCCFR.h numbers them (checked against C++ test vectors).
const RazzEngine = (() => {
  const GROUP = [0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 5, 5, 6];
  const POT_LIMITS = [1, 2, 3.5, 5.5, 8.5, 13];
  const f = Math.fround;
  const pairIdx = (a, b) => { if (a > b) [a, b] = [b, a]; return 13 * a - a * (a - 1) / 2 + (b - a); };
  // index of a sorted 4-rank multiset (lexicographic order, at most 4 of a rank)
  const M4 = new Int32Array(13 ** 4).fill(-1);
  { let n = 0; const rec = (cur, from) => {
      if (cur.length === 4) { M4[((cur[0] * 13 + cur[1]) * 13 + cur[2]) * 13 + cur[3]] = n++; return; }
      for (let r = from; r < 13; r++) { if (cur.filter(x => x === r).length >= 4) continue; cur.push(r); rec(cur, r); cur.pop(); }
    }; rec([], 0); }
  const idx4 = rs => { const s = [...rs].sort((x, y) => x - y); return M4[((s[0] * 13 + s[1]) * 13 + s[2]) * 13 + s[3]]; };
  function shape(counts, maxn) {
    let n = 0, hi = 0, sec = 0;
    for (let r = 0; r < 13 && n < maxn; r++) if (counts[r]) { sec = hi; hi = r; n++; }
    if (n === 1) sec = hi;
    return (n - 1) * 169 + hi * 13 + sec;
  }
  const counts = rs => { const c = new Array(13).fill(0); for (const r of rs) c[r]++; return c; };
  const bc26 = (r1, r2) => Math.max(r1, r2) * 2 + (r1 === r2 ? 1 : 0);
  function bc14(ups) { let hi = 0, paired = false; const c = new Array(13).fill(0); for (const r of ups) { hi = Math.max(hi, r); paired = paired || c[r]++ > 0; } return GROUP[hi] * 2 + (paired ? 1 : 0); }
  function potLevel(c) { let l = 0; while (l < 6 && c > f(f(POT_LIMITS[l]) + f(1e-4))) l++; return l; }
  const upcards = street => Math.min(street, 6) - 2;
  function boardKey(ups) {
    const cnt = new Array(13).fill(0); let maxc = 0;
    for (const r of ups) maxc = Math.max(maxc, ++cnt[r]);
    const distinct = cnt.filter(x => x > 0).length;
    let v = (ups.length - distinct) * 10 + maxc;
    for (let c = 4; c >= 1; c--) for (let r = 12; r >= 0; r--) if (cnt[r] === c) v = v * 14 + r + 1;
    for (let k = distinct; k < 4; k++) v *= 14;
    return v;
  }

  function create(M, bins) {
    const L = M.layout, P = M.params, G = { 3: M.graphs.third, later: M.graphs.later };
    const graph = st => st === 3 ? G[3] : G.later;
    const NO = 5 * 169, NB = 4 * 169;
    // first information set of each street (older exports give the sizes of the v1 layout instead)
    const st0 = L.start || [0, L.size3, L.size3 + L.size4, L.size3 + L.size4 + L.size_late, L.size3 + L.size4 + 2 * L.size_late];
    const starts = { 3: st0[0], 4: st0[1], 5: st0[2], 6: st0[3], 7: st0[4] };
    const nfeatures = street => L.late_features && street < 7 ? 6 : 1;
    // v2 features on 5th/6th street: made low (5 different ranks) x dead outs (ranks A-8 you lack, showing on the opponent's board: 0, 1, 2+)
    // v3 seventh street: your low class (made: 5th and 4th lowest ranks; four ranks: the 4th lowest) and the opponent's board
    function lowClass7(own) {
      const d = []; for (let r = 0; r < 13; r++) if (own[r]) d.push(r);
      if (d.length >= 5) { const hi = d[4], sec = d[3]; return (hi - 4) * (hi - 3) / 2 + (sec - 3); }
      if (d.length === 4) return 45 + (d[3] - 3);
      return 55;
    }
    function board7(board) {
      let n = 0, hi = 0; for (let r = 0; r < 13; r++) if (board[r]) { n++; hi = r; }
      return (n >= 4 ? 0 : n === 3 ? 1 : 2) * 7 + GROUP[hi];
    }
    function lateFeature(own, opp) {
      let distinct = 0, dead = 0;
      for (let r = 0; r < 13; r++) distinct += own[r] > 0;
      for (let r = 0; r <= 7; r++) if (!own[r]) dead += opp[r];
      return (distinct >= 5 ? 3 : 0) + Math.min(dead, 2);
    }
    const S = { 3: bins.s3, 4: bins.s4, 5: bins.s5, 6: bins.s6, 7: bins.s7 };
    const betSize = st => st <= 4 ? P.small_bet : P.big_bet;

    function newHand(up0, up1, bringIn) {
      const a = f(P.ante);
      return { ups: [[up0], [up1]], street: 3, node: 0, first: bringIn, bringIn, line3: -1, initiative: -1, aggressor: -1,
        c: [a, a], streetStart: a, folder: -1, needDeal: false };
    }
    const clone = s => ({ ...s, ups: [s.ups[0].slice(), s.ups[1].slice()], c: s.c.slice() });
    const node = s => graph(s.street).nodes[s.node];
    const actor = s => node(s).actor === 0 ? s.first : 1 - s.first;
    const actions = s => node(s).actions;
    const isOver = s => s.folder >= 0 || s.street >= 8;
    function firstToAct(s) {
      const nup = upcards(s.street);
      const k0 = boardKey(s.ups[0].slice(0, nup)), k1 = boardKey(s.ups[1].slice(0, nup));
      if (k0 !== k1) return k0 < k1 ? 0 : 1;
      return 1 - s.bringIn;
    }
    function apply(s0, ch) {
      const s = clone(s0), n = node(s), pl = actor(s), a = n.actions.indexOf(ch);
      if (a < 0) throw new Error("Action " + ch + " is not possible here");
      const top = Math.max(s.c[0], s.c[1]);
      if (ch === "i") s.c[pl] = f(P.ante + P.bring_in);
      else if (ch === "C") { s.c[pl] = f(P.ante + P.small_bet); s.aggressor = pl; }
      else if (ch === "b" || ch === "r") { s.c[pl] = f(top + f(betSize(s.street))); s.aggressor = pl; }
      else if (ch === "c") s.c[pl] = top;
      else if (ch === "f") { s.folder = pl; return s; }
      const next = n.next[a];
      if (next >= 0) { s.node = next; return s; }
      if (s.street === 3) s.line3 = G[3].lines[n.seq + ch];
      s.initiative = s.aggressor; s.aggressor = -1;
      s.street++; s.node = 0; s.streetStart = s.c[0];
      if (s.street <= 6) s.needDeal = true;
      else if (s.street === 7) s.first = firstToAct(s);
      return s;
    }
    function deal(s0, r0, r1) {
      const s = clone(s0);
      s.ups[0].push(r0); s.ups[1].push(r1); s.needDeal = false; s.first = firstToAct(s);
      return s;
    }
    // Information set (street and index within the street's table) of player pl holding `hidden` down cards
    function infoset(s, pl, hidden) {
      const op = 1 - pl, nd = node(s), ibi = s.bringIn === pl ? 1 : 0, ifirst = s.first === pl ? 1 : 0;
      const mine = s.ups[pl], theirs = s.ups[op];
      if (s.street === 3) {
        const key = (pairIdx(hidden[0], hidden[1]) * 13 + mine[0]) * 13 + theirs[0];
        return (key * 2 + ibi) * L.n3 + s.node;
      }
      if (s.street === 4) {
        const bucket = bins.bucket4[idx4([hidden[0], hidden[1], mine[0], mine[1]]) * 91 + pairIdx(theirs[0], theirs[1])];
        const ob = L.opp_boards4 === 91 ? pairIdx(theirs[0], theirs[1]) : bc26(theirs[0], theirs[1]);   // v4: the opponent's upcards exactly
        const key = (bucket * 26 + bc26(mine[0], mine[1])) * (L.opp_boards4 || 26) + ob;
        return (((key * 2 + ibi) * L.lines3 + s.line3) * 2 + ifirst) * L.nl + s.node;
      }
      const nup = upcards(s.street), myUps = mine.slice(0, nup), opUps = theirs.slice(0, nup);
      const own = counts([...hidden, ...myUps]), opp = counts(opUps);
      const init0 = s.initiative < 0 ? 0 : (s.initiative === pl ? 1 : 2);
      if (s.street === 7 && L.classes7) {
        const key7 = (lowClass7(own) * 21 + board7(opp)) * 14 + bc14(myUps);
        return (((key7 * 7 + potLevel(s.streetStart)) * 3 + init0) * 2 + ifirst) * L.nl + s.node;
      }
      const so = shape(own, 5), sb = shape(opp, 4);
      const bucket = bins.late[(s.street - 5) * NO * NB + so * NB + sb];
      const F = nfeatures(s.street), feat = F > 1 ? lateFeature(own, opp) : 0;
      const key = ((bucket * F + feat) * 14 + bc14(myUps)) * 14 + bc14(opUps);
      const init = s.initiative < 0 ? 0 : (s.initiative === pl ? 1 : 2);
      return (((key * 7 + potLevel(s.streetStart)) * 3 + init) * 2 + ifirst) * L.nl + s.node;
    }
    const globalIndex = (s, pl, hidden) => starts[s.street] + infoset(s, pl, hidden);
    // Average strategy of player pl holding `hidden`: {p: [...], visited}
    function strategy(s, pl, hidden) {
      const na = actions(s).length, I = infoset(s, pl, hidden), t = S[s.street], b0 = t[I * 3];
      if (b0 === 255) return { p: new Array(na).fill(1 / na), visited: false };
      let sum = 0; const p = [];
      for (let a = 0; a < na; a++) { p.push(t[I * 3 + a]); sum += t[I * 3 + a]; }
      return { p: p.map(x => sum > 0 ? x / sum : 1 / na), visited: true };
    }
    return { newHand, apply, deal, actor, actions, isOver, infoset, globalIndex, strategy, upcards, params: P, manifest: M };
  }
  // A-5 low of 5 to 7 ranks (straights and flushes do not count): a number, smaller = better
  function lowValue(ranks) {
    let best = Infinity;
    const n = ranks.length, pick = [];
    const rec = (from) => {
      if (pick.length === 5) {
        const cnt = new Array(13).fill(0); for (const i of pick) cnt[ranks[i]]++;
        const groups = []; for (let r = 0; r < 13; r++) if (cnt[r]) groups.push([cnt[r], r]);
        groups.sort((x, y) => y[0] - x[0] || y[1] - x[1]);
        const pattern = groups.map(g => g[0]).join("");
        const cat = { "11111": 0, "2111": 1, "221": 2, "311": 3, "32": 4, "41": 5 }[pattern];
        let v = cat; for (const [c, r] of groups) for (let k = 0; k < c; k++) v = v * 13 + r;
        if (v < best) best = v;
        return;
      }
      for (let i = from; i < n; i++) { pick.push(i); rec(i + 1); pick.pop(); }
    };
    rec(0);
    return best;
  }
  // Name of a low, e.g. "8-6-4-2-A" or "pair of 7s"
  function lowName(ranks) {
    const R = "A23456789TJQK", d = [...new Set(ranks)].sort((a, b) => a - b);
    if (d.length >= 5) return d.slice(0, 5).reverse().map(r => R[r]).join("-");
    return d.length === 4 ? "one pair" : d.length === 3 ? "two pair" : "trips or worse";
  }

  // ---------------------------------------------------------------------------------------------------------
  // Seventh street solved on the fly with exact cards (a port of RazzSubgame.h, checked against it).
  //   later: the manifest's later-street betting graph; params: stakes; spot: {ups: [[4 ranks], [4 ranks]],
  //   contribution, first}; L: [91 likelihoods of player 0's down pairs, ... of player 1's].
  // Returns an object with solve(iterations) and strategy(player, graphNode, [3 hidden ranks]) -> probs or null.
  // Hands below minWeight x the range total are left out, except those in include[p] (e.g. the actual cards).
  function SeventhStreet(later, params, spot, L, minWeight = 1e-9, include = [[], []]) {
    const choose = (n, k) => { if (k < 0 || k > n) return 0; let r = 1; for (let i = 0; i < k; i++) r = r * (n - i) / (i + 1); return r; };
    const avail = new Array(13).fill(4);
    for (const u of spot.ups) for (const r of u) avail[r]--;
    const ways = (av, cnt) => { let w = 1; for (let r = 0; r < 13; r++) if (cnt[r]) w *= choose(av[r], cnt[r]); return w; };
    const hands = [[], []];
    for (let p = 0; p < 2; p++) {
      let total = 0; const list = [];
      for (let a = 0; a < 13; a++) for (let b = a; b < 13; b++) for (let c = b; c < 13; c++) {
        const cnt = new Array(13).fill(0); cnt[a]++; cnt[b]++; cnt[c]++;
        let ok = true; for (let r = 0; r < 13; r++) ok = ok && cnt[r] <= avail[r];
        if (!ok) continue;
        const l = (L[p][pairIdx(a, b)] + L[p][pairIdx(a, c)] + L[p][pairIdx(b, c)]) / 3;
        const w = l * ways(avail, cnt);
        if (w <= 0) continue;
        list.push({ r: [a, b, c], cnt, weight: w, low: lowValue([a, b, c, ...spot.ups[p]]) });
        total += w;
      }
      const keep = new Set((include[p] || []).map(r => [...r].sort((x, y) => x - y).join(",")));
      for (const h of list) if (h.weight >= minWeight * total || keep.has(h.r.join(","))) hands[p].push(h);
      if (!hands[p].length) throw new Error("empty range");
    }
    const n0 = hands[0].length, n1 = hands[1].length;
    const J = new Float64Array(n0 * n1), Sg = new Float64Array(n0 * n1);
    let tot = 0;
    for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
      const left = avail.map((x, r) => x - hands[0][i].cnt[r]);
      let ok = true; for (let r = 0; r < 13; r++) ok = ok && hands[1][j].cnt[r] <= left[r];
      if (!ok) continue;
      const w = hands[0][i].weight * hands[1][j].weight / ways(avail, hands[1][j].cnt) * ways(left, hands[1][j].cnt);
      J[i * n1 + j] = w; tot += w;
    }
    for (let k = 0; k < J.length; k++) J[k] /= tot;
    for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
      const a = hands[0][i].low, b = hands[1][j].low;
      Sg[i * n1 + j] = J[i * n1 + j] * (a < b ? 1 : a > b ? -1 : 0);
    }
    // The betting tree
    const tree = [];
    const terminal = (folder, c0, c1) => { tree.push({ actor: -1, folder, c: [c0, c1] }); return tree.length - 1; };
    function build(g, c0, c1) {
      const id = tree.length; tree.push(null);
      const n = later.nodes[g], actor = n.actor === 0 ? spot.first : 1 - spot.first, child = [];
      for (let a = 0; a < n.actions.length; a++) {
        const ch = n.actions[a], c = [c0, c1], top = Math.max(c0, c1);
        if (ch === "f") { child.push(terminal(actor, c0, c1)); continue; }
        if (ch === "b" || ch === "r") c[actor] = top + params.big_bet;
        if (ch === "c") c[actor] = top;
        child.push(n.next[a] >= 0 ? build(n.next[a], c[0], c[1]) : terminal(-1, c[0], c[1]));
      }
      tree[id] = { actor, graphNode: g, actions: n.actions, child, c: [c0, c1], folder: -1 };
      return id;
    }
    build(0, spot.contribution, spot.contribution);
    const byGraph = new Map(); tree.forEach((t, i) => { if (t.actor >= 0) byGraph.set(t.graphNode, i); });
    const regret = tree.map(t => t.actor >= 0 ? new Float64Array(hands[t.actor].length * t.actions.length) : null);
    const sum = tree.map(t => t.actor >= 0 ? new Float64Array(hands[t.actor].length * t.actions.length) : null);
    function matvec(p, M, v) {
      if (p === 0) { const out = new Float64Array(n0); for (let i = 0; i < n0; i++) { let s = 0; const o = i * n1; for (let j = 0; j < n1; j++) s += M[o + j] * v[j]; out[i] = s; } return out; }
      const out = new Float64Array(n1);
      for (let i = 0; i < n0; i++) { const x = v[i]; if (x === 0) continue; const o = i * n1; for (let j = 0; j < n1; j++) out[j] += M[o + j] * x; }
      return out;
    }
    function terminalValues(t, p, theirs) {
      const n = tree[t];
      if (n.folder >= 0) { const v = matvec(p, J, theirs), u = n.folder === p ? -n.c[p] : n.c[1 - p]; for (let k = 0; k < v.length; k++) v[k] *= u; return v; }
      const v = matvec(p, Sg, theirs), u = (p === 0 ? 1 : -1) * n.c[0]; for (let k = 0; k < v.length; k++) v[k] *= u; return v;
    }
    function current(t, h, out) {
      const na = tree[t].actions.length, R = regret[t]; let s = 0;
      for (let a = 0; a < na; a++) s += Math.max(0, R[h * na + a]);
      for (let a = 0; a < na; a++) out[a] = s > 0 ? Math.max(0, R[h * na + a]) / s : 1 / na;
    }
    function cfr(t, p, mine, theirs, weight) {
      const n = tree[t];
      if (n.actor < 0) return terminalValues(t, p, theirs);
      const na = n.actions.length, ap = n.actor, nh = hands[ap].length, sigma = new Float64Array(nh * na), tmp = new Float64Array(na);
      for (let h = 0; h < nh; h++) { current(t, h, tmp); for (let a = 0; a < na; a++) sigma[h * na + a] = tmp[a]; }
      if (ap === p) {
        const cv = [], v = new Float64Array(nh);
        for (let a = 0; a < na; a++) {
          const m2 = new Float64Array(nh); for (let h = 0; h < nh; h++) m2[h] = mine[h] * sigma[h * na + a];
          cv.push(cfr(n.child[a], p, m2, theirs, weight));
          for (let h = 0; h < nh; h++) v[h] += sigma[h * na + a] * cv[a][h];
        }
        const R = regret[t], S = sum[t];
        for (let h = 0; h < nh; h++) for (let a = 0; a < na; a++) {
          R[h * na + a] += cv[a][h] - v[h];                          // Discounted CFR (see discount)
          S[h * na + a] += weight * weight * mine[h] * sigma[h * na + a];
        }
        return v;
      }
      const v = new Float64Array(hands[p].length);
      for (let a = 0; a < na; a++) {
        const t2 = new Float64Array(nh); for (let h = 0; h < nh; h++) t2[h] = theirs[h] * sigma[h * na + a];
        const cv = cfr(n.child[a], p, mine, t2, weight);
        for (let h = 0; h < v.length; h++) v[h] += cv[h];
      }
      return v;
    }
    let done = 0;
    const index = [new Map(), new Map()];
    hands.forEach((hs, p) => hs.forEach((h, k) => index[p].set(h.r.join(","), k)));
    return {
      hands, tree,
      solve(iterations) {
        for (let it = 0; it < iterations; it++, done++) {
          for (let p = 0; p < 2; p++) cfr(0, p, new Float64Array(hands[p].length).fill(1), new Float64Array(hands[1 - p].length).fill(1), done + 1);
          discount(regret, done + 1);
        }
      },
      get iterations() { return done; },
      // What a lookup needs (plain data: can be sent from a worker)
      exportSolution() {
        return { kind: 7, tree: tree.map(t => ({ actor: t.actor, graphNode: t.graphNode, actions: t.actions, child: t.child })),
          hands: hands.map(hs => hs.map(h => h.r)), sum };
      },
    };
  }
  // Discounted CFR (alpha 1.5, beta 0; Brown & Sandholm 2019): converges about 3x faster than CFR+ here
  function discount(regret, t) {
    const pos = Math.pow(t, 1.5) / (Math.pow(t, 1.5) + 1);
    for (const R of regret) if (R) for (let k = 0; k < R.length; k++) R[k] *= R[k] > 0 ? pos : 0.5;
  }
  const averageOf = (S, k, na) => { let s = 0; const out = []; for (let a = 0; a < na; a++) s += S[k * na + a]; for (let a = 0; a < na; a++) out.push(s > 0 ? S[k * na + a] / s : 1 / na); return out; };
  // A solved subgame (from exportSolution) as a lookup:
  //   seventh street: strategy(pl, path, hidden) with path = the actions so far on seventh street
  //   sixth street:   the same with path = the actions since sixth street started (both streets)
  // hidden = [down, down] (6th) or [down, down, seventh card] (7th). Returns probabilities, or null.
  function solution(sol) {
    const tree = sol.tree;
    if (sol.kind === 5) {   // fifth street: strategy(pl, path on fifth street, [down ranks])
      const idx = [new Map(), new Map()];
      sol.pairs.forEach((ps, p) => ps.forEach((q, k) => idx[p].set(q.join(","), k)));
      return {
        kind: 5,
        strategy(pl, path, hidden) {
          let t = 0;
          for (const ch of path) { const n = tree[t]; if (!n.actions) return null; const a = n.actions.indexOf(ch); if (a < 0) return null; t = n.child[a]; }
          if (tree[t].actor !== pl) return null;
          const k = idx[pl].get([Math.min(hidden[0], hidden[1]), Math.max(hidden[0], hidden[1])].join(","));
          return k === undefined ? null : averageOf(sol.sum[t], k, tree[t].actions.length);
        },
      };
    }
    const walk = path => {
      let t = 0;
      for (const ch of path) {
        const n = tree[t]; if (!n.actions) return -1;
        const a = n.actions.indexOf(ch); if (a < 0) return -1;
        t = n.child[a];
        if (tree[t].chance) t = tree[t].child[0];
      }
      return t;
    };
    const idx = [new Map(), new Map()], idx6 = [new Map(), new Map()];
    if (sol.kind === 7) sol.hands.forEach((hs, p) => hs.forEach((r, k) => idx[p].set(r.join(","), k)));
    else {
      sol.pairs.forEach((ps, p) => ps.forEach((q, k) => idx6[p].set(q.join(","), k)));
      sol.hands7.forEach((hs, p) => hs.forEach((h, k) => idx[p].set(sol.pairs[p][h[0]].join(",") + "|" + h[1], k)));
    }
    return {
      kind: sol.kind,
      strategy(pl, path, hidden) {
        const t = walk(path); if (t < 0 || tree[t].actor !== pl) return null;
        let k;
        if (sol.kind === 7) k = idx[pl].get([...hidden].sort((a, b) => a - b).join(","));
        else if (tree[t].street === 6) k = idx6[pl].get([Math.min(hidden[0], hidden[1]), Math.max(hidden[0], hidden[1])].join(","));
        else k = idx[pl].get([Math.min(hidden[0], hidden[1]), Math.max(hidden[0], hidden[1])].join(",") + "|" + hidden[2]);
        if (k === undefined) return null;
        return averageOf(sol.sum[t], k, tree[t].actions.length);
      },
    };
  }

  // ---------------------------------------------------------------------------------------------------------
  // Sixth and seventh street solved on the fly (a port of RazzSubgame6.h, checked against it). spot: {ups (after
  // sixth street's card), contribution, first}; L: the blueprint likelihoods of each player's 91 down pairs from
  // 3rd to 5th street. On seventh street a hand is (down pair, seventh card): perfect recall.
  // Showdown and fold values with exact card removal in O(M) instead of O(M^2) (the C++ RankRemovalKernel.h):
  // the ways both hands can be dealt factor as A_x B_y prod_r (1 + g_r(x_r, y_r)), g_r(a, b) = (n_r - a)_b / (n_r)_b - 1,
  // nonzero only on ranks both hold. Expanding over the (at most 3) ranks of x, the opponent's hands are grouped by
  // (ranks, counts there), each group sorted by strength, and every own hand needs ~20 lookups in running totals.
  // apply(v, signedOut, unsignedOut): unsigned = sum_y v_y prod(1 + g); signed: +1 where x is lower (better), -1 worse.
  function removalKernel(n, own, ownLow, opp, oppLow) {
    const fall = (m, t) => { if (m < t) return 0; let w = 1; for (let i = 0; i < t; i++) w *= m - i; return w; };
    const g = (r, a, b) => fall(n[r] - a, b) / fall(n[r], b) - 1;
    const id = new Map(), members = [], byRanks = new Map();
    const bucket = k => { let b = id.get(k); if (b === undefined) { b = members.length; id.set(k, b); members.push([]); } return b; };
    bucket("");
    opp.forEach((cnt, y) => {
      const rc = []; for (let r = 0; r < 13; r++) if (cnt[r]) rc.push([r, cnt[r]]);
      for (let mask = 0; mask < (1 << rc.length); mask++) {
        const sub = rc.filter((_, j) => mask & (1 << j)), k = sub.map(([r, c]) => r + ":" + c).join(",");
        const fresh = !id.has(k), b = bucket(k);
        members[b].push(y);
        if (fresh && sub.length) { const kr = sub.map(([r]) => r).join(","); if (!byRanks.has(kr)) byRanks.set(kr, []); byRanks.get(kr).push([b, sub]); }
      }
    });
    const nb = members.length, start = new Int32Array(nb + 1), order = [], lowSorted = [];
    members.forEach((ms, b) => { ms.sort((a, c) => oppLow[a] - oppLow[c]); start[b + 1] = start[b] + ms.length; for (const y of ms) { order.push(y); lowSorted.push(oppLow[y]); } });
    const lower = (lo, hi, x, strict) => { while (lo < hi) { const mid = (lo + hi) >> 1; if (strict ? lowSorted[mid] < x : lowSorted[mid] <= x) lo = mid + 1; else hi = mid; } return lo; };
    const coef = [], base = [], len = [], lt = [], le = [], termStart = [0];
    own.forEach((cnt, x) => {
      const ranks = []; for (let r = 0; r < 13; r++) if (cnt[r]) ranks.push(r);
      const add = (b, c) => { coef.push(c); base.push(start[b] + b); len.push(start[b + 1] - start[b]);
        lt.push(lower(start[b], start[b + 1], ownLow[x], true) - start[b]); le.push(lower(start[b], start[b + 1], ownLow[x], false) - start[b]); };
      for (let mask = 0; mask < (1 << ranks.length); mask++) {
        const S = ranks.filter((_, j) => mask & (1 << j));
        if (!S.length) { add(0, 1); continue; }
        for (const [b, counts] of byRanks.get(S.join(",")) || []) { let c = 1; for (const [r, k] of counts) c *= g(r, cnt[r], k); if (c !== 0) add(b, c); }
      }
      termStart.push(coef.length);
    });
    const C = Float64Array.from(coef), B = Int32Array.from(base), Ln = Int32Array.from(len), LT = Int32Array.from(lt), LE = Int32Array.from(le), TS = Int32Array.from(termStart);
    const ord = Int32Array.from(order), P = new Float64Array(order.length + nb), nx = own.length;
    let PB = new Float64Array(0);
    return {
      // K vectors at once: v[y * K + j] -> out[x * K + j] (signed, or unsigned)
      applyBatch(v, K, out, signed) {
        const need = (order.length + nb) * K; if (PB.length < need) PB = new Float64Array(need);
        for (let b = 0; b < nb; b++) {
          const q = (start[b] + b) * K; for (let j = 0; j < K; j++) PB[q + j] = 0;
          for (let k = start[b]; k < start[b + 1]; k++) { const src = ord[k] * K, prev = q + (k - start[b]) * K, cur = prev + K; for (let j = 0; j < K; j++) PB[cur + j] = PB[prev + j] + v[src + j]; }
        }
        for (let x = 0; x < nx; x++) {
          const o = x * K; for (let j = 0; j < K; j++) out[o + j] = 0;
          for (let k = TS[x], e = TS[x + 1]; k < e; k++) {
            const c = C[k], q = B[k] * K, tot = q + Ln[k] * K;
            if (signed) { const le = q + LE[k] * K, lt = q + LT[k] * K; for (let j = 0; j < K; j++) out[o + j] += c * ((PB[tot + j] - PB[le + j]) - PB[lt + j]); }
            else for (let j = 0; j < K; j++) out[o + j] += c * PB[tot + j];
          }
        }
      },
      apply(v, signedOut, unsignedOut) {
        for (let b = 0; b < nb; b++) { let s = 0; const o = start[b] + b; P[o] = 0; for (let k = start[b]; k < start[b + 1]; k++) { s += v[ord[k]]; P[o + k - start[b] + 1] = s; } }
        if (signedOut) for (let x = 0; x < nx; x++) {
          let sg = 0;
          for (let k = TS[x], e = TS[x + 1]; k < e; k++) { const q = B[k], tot = P[q + Ln[k]]; sg += C[k] * ((tot - P[q + LE[k]]) - P[q + LT[k]]); }
          signedOut[x] = sg;
        }
        if (unsignedOut) for (let x = 0; x < nx; x++) {
          let us = 0;
          for (let k = TS[x], e = TS[x + 1]; k < e; k++) us += C[k] * P[B[k] + Ln[k]];
          unsignedOut[x] = us;
        }
      },
    };
  }
  function SixthStreet(later, params, spot, L, minWeight = 1e-9, include = [[], []]) {
    const fall = (n, t) => { if (n < t) return 0; let w = 1; for (let i = 0; i < t; i++) w *= n - i; return w; };
    const n = new Array(13).fill(4);
    for (const u of spot.ups) for (const r of u) n[r]--;
    // multisets of three ranks
    const ms = [], msId = new Map();
    for (let a = 0; a < 13; a++) for (let b = a; b < 13; b++) for (let c = b; c < 13; c++) {
      const cnt = new Array(13).fill(0); cnt[a]++; cnt[b]++; cnt[c]++;
      let ok = true; for (let r = 0; r < 13; r++) ok = ok && cnt[r] <= n[r];
      if (!ok) continue;
      msId.set(a * 169 + b * 13 + c, ms.length); ms.push(cnt);
    }
    const pairs = [[], []], hands7 = [[], []], lows = [[], []];
    for (let p = 0; p < 2; p++) {
      const keep = new Set((include[p] || []).map(r => [Math.min(r[0], r[1]), Math.max(r[0], r[1])].join(",")));
      const list = []; let total = 0;
      for (let a = 0; a < 13; a++) for (let b = a; b < 13; b++) {
        if (n[a] < 1 + (a === b) || n[b] < 1) continue;
        const l = L[p][pairIdx(a, b)];
        const w = l * (a === b ? fall(n[a], 2) : fall(n[a], 1) * fall(n[b], 1));
        if (w <= 0) continue;
        list.push({ a, b, f: l / (a === b ? 2 : 1), w }); total += w;
      }
      for (const q of list) if (q.w >= minWeight * total || keep.has(q.a + "," + q.b)) pairs[p].push(q);
      if (!pairs[p].length) throw new Error("empty range");
      pairs[p].forEach((q, i) => { for (let c = 0; c < 13; c++) {
        if (n[c] - (q.a === c) - (q.b === c) <= 0) continue;
        const r3 = [q.a, q.b, c].sort((x, y) => x - y);
        hands7[p].push({ pair: i, c, m: msId.get(r3[0] * 169 + r3[1] * 13 + r3[2]) });
      } });
      lows[p] = ms.map(cnt => { const rs = []; cnt.forEach((k, r) => { for (let i = 0; i < k; i++) rs.push(r); }); return lowValue([...rs, ...spot.ups[p]]); });
    }
    const M = ms.length, A = new Float64Array(M);
    for (let m = 0; m < M; m++) { let w = 1; for (let r = 0; r < 13; r++) if (ms[m][r]) w *= fall(n[r], ms[m][r]); A[m] = w; }
    const n0 = pairs[0].length, n1 = pairs[1].length, K6 = new Float64Array(n0 * n1);
    let Z = 0;
    for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
      const t = new Array(13).fill(0); t[pairs[0][i].a]++; t[pairs[0][i].b]++; t[pairs[1][j].a]++; t[pairs[1][j].b]++;
      let w = 1; for (let r = 0; r < 13 && w > 0; r++) if (t[r]) w *= fall(n[r], t[r]);
      K6[i * n1 + j] = w; Z += pairs[0][i].f * pairs[1][j].f * w;
    }
    const unseen = n.reduce((x, y) => x + y, 0), norm = 1 / Z, norm7 = norm / ((unseen - 4) * (unseen - 5));
    const reach = hands7.map(hs => Int32Array.from([...new Set(hs.map(h => h.m))].sort((a, b) => a - b)));
    // one kernel per player: own multisets reach[p], the opponent's reach[1 - p]
    const kernels = [0, 1].map(p => removalKernel(n, Array.from(reach[p], m => ms[m]), Array.from(reach[p], m => lows[p][m]),
                                                  Array.from(reach[1 - p], m => ms[m]), Array.from(reach[1 - p], m => lows[1 - p][m])));
    const kIn = [0, 1].map(p => new Float64Array(reach[1 - p].length)), kOut = [0, 1].map(p => new Float64Array(reach[p].length));
    // the tree: sixth street, chance (the seventh cards), seventh street
    const tree = [];
    const leaf = (street, folder, c0, c1) => { tree.push({ street, actor: -1, folder, c: [c0, c1] }); return tree.length - 1; };
    function build(g, street, c0, c1) {
      const id = tree.length; tree.push(null);
      const nd = later.nodes[g], actor = nd.actor === 0 ? spot.first : 1 - spot.first, child = [];
      for (let a = 0; a < nd.actions.length; a++) {
        const ch = nd.actions[a], c = [c0, c1], top = Math.max(c0, c1);
        if (ch === "f") { child.push(leaf(street, actor, c0, c1)); continue; }
        if (ch === "b" || ch === "r") c[actor] = top + params.big_bet;
        if (ch === "c") c[actor] = top;
        if (nd.next[a] >= 0) child.push(build(nd.next[a], street, c[0], c[1]));
        else if (street === 6) {
          const ch6 = tree.length; tree.push({ street: 6, actor: -1, folder: -1, chance: true, c: [c[0], c[1]], child: [] });
          tree[ch6].child.push(build(0, 7, c[0], c[1]));
          child.push(ch6);
        } else child.push(leaf(7, -1, c[0], c[1]));
      }
      tree[id] = { street, actor, graphNode: g, actions: nd.actions, child, c: [c0, c1], folder: -1 };
      return id;
    }
    build(0, 6, spot.contribution, spot.contribution);
    const nh = (p, street) => street === 6 ? pairs[p].length : hands7[p].length;
    const regret = tree.map(t => t.actor >= 0 ? new Float64Array(nh(t.actor, t.street) * t.actions.length) : null);
    const sum = tree.map(t => t.actor >= 0 ? new Float64Array(nh(t.actor, t.street) * t.actions.length) : null);
    function terminal(t, p, theirs) {
      const nd = tree[t], o = 1 - p;
      if (nd.street === 6) {
        const v = new Float64Array(pairs[p].length);
        for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
          const w = K6[i * n1 + j]; if (!w) continue;
          if (p === 0) v[i] += w * pairs[1][j].f * theirs[j]; else v[j] += w * pairs[0][i].f * theirs[i];
        }
        const u = (nd.folder === p ? -nd.c[p] : nd.c[o]) * norm;
        for (let i = 0; i < v.length; i++) v[i] *= u * pairs[p][i].f;
        return v;
      }
      const R = new Float64Array(M), w = new Float64Array(M);
      const ho = hands7[o];
      for (let h = 0; h < ho.length; h++) R[ho[h].m] += pairs[o][ho[h].pair].f * theirs[h];
      // only the multisets each player can hold
      const rows = reach[p], cols = reach[o], vin = kIn[p], vout = kOut[p];
      for (let b = 0; b < cols.length; b++) vin[b] = R[cols[b]] * A[cols[b]];
      if (nd.folder >= 0) kernels[p].apply(vin, null, vout); else kernels[p].apply(vin, vout, null);
      for (let a = 0; a < rows.length; a++) w[rows[a]] = A[rows[a]] * vout[a];
      const u = nd.folder >= 0 ? (nd.folder === p ? -nd.c[p] : nd.c[o]) : nd.c[0];   // showdown: + where p wins
      const hp = hands7[p], v = new Float64Array(hp.length);
      for (let h = 0; h < hp.length; h++) v[h] = u * norm7 * pairs[p][hp[h].pair].f * w[hp[h].m];
      return v;
    }
    const expand = (p, r6) => { const hp = hands7[p], r7 = new Float64Array(hp.length); for (let h = 0; h < hp.length; h++) r7[h] = r6[hp[h].pair]; return r7; };
    const collapse = (p, v7) => { const v6 = new Float64Array(pairs[p].length), hp = hands7[p]; for (let h = 0; h < hp.length; h++) v6[hp[h].pair] += v7[h]; return v6; };
    function cfr(t, p, mine, theirs, weight) {
      const nd = tree[t];
      if (nd.chance) return collapse(p, cfr(nd.child[0], p, expand(p, mine), expand(1 - p, theirs), weight));
      if (nd.actor < 0) return terminal(t, p, theirs);
      const na = nd.actions.length, ap = nd.actor, H = nh(ap, nd.street), sigma = new Float64Array(H * na), R = regret[t];
      for (let h = 0; h < H; h++) {
        let s = 0; for (let a = 0; a < na; a++) s += Math.max(0, R[h * na + a]);
        for (let a = 0; a < na; a++) sigma[h * na + a] = s > 0 ? Math.max(0, R[h * na + a]) / s : 1 / na;
      }
      if (ap === p) {
        const cv = [], v = new Float64Array(H);
        for (let a = 0; a < na; a++) {
          const m2 = new Float64Array(H); for (let h = 0; h < H; h++) m2[h] = mine[h] * sigma[h * na + a];
          cv.push(cfr(nd.child[a], p, m2, theirs, weight));
          for (let h = 0; h < H; h++) v[h] += sigma[h * na + a] * cv[a][h];
        }
        const S = sum[t];
        for (let h = 0; h < H; h++) for (let a = 0; a < na; a++) {
          R[h * na + a] += cv[a][h] - v[h];
          S[h * na + a] += weight * weight * mine[h] * sigma[h * na + a];
        }
        return v;
      }
      const v = new Float64Array(nh(p, nd.street));
      for (let a = 0; a < na; a++) {
        const t2 = new Float64Array(H); for (let h = 0; h < H; h++) t2[h] = theirs[h] * sigma[h * na + a];
        const cv = cfr(nd.child[a], p, mine, t2, weight);
        for (let h = 0; h < v.length; h++) v[h] += cv[h];
      }
      return v;
    }
    let done = 0;
    return {
      pairs, hands7, tree,
      solve(iterations) {
        for (let it = 0; it < iterations; it++, done++) {
          for (let p = 0; p < 2; p++) cfr(0, p, new Float64Array(pairs[p].length).fill(1), new Float64Array(pairs[1 - p].length).fill(1), done + 1);
          discount(regret, done + 1);
        }
      },
      get iterations() { return done; },
      exportSolution() {
        return { kind: 6, tree: tree.map(t => ({ street: t.street, actor: t.actor, actions: t.actions, child: t.child, chance: !!t.chance })),
          pairs: pairs.map(ps => ps.map(q => [q.a, q.b])), hands7: hands7.map(hs => hs.map(h => [h.pair, h.c])), sum };
      },
    };
  }
  // Fifth street solved on the fly (the C++ RazzSubgame5.h, batched): fifth- and sixth-street betting with exact cards
  // (both players' down pairs, all pairs of sixth cards, card removal), then the seventh cards and the showdown without
  // seventh-street betting (sixth and seventh street are re-solved when they come). spot = {ups: [[3 ranks], [3 ranks]],
  // contribution, first, bringIn}; L: the pair likelihoods (91 each). minWeight: pairs below this share of the
  // largest weight are left out (include: pairs [a, b] kept anyway).
  // subset: which pairs of sixth cards (indices into all of them, in order) this copy works on (null: all) - the pages
  // split them over several workers (FifthStreetParallel) and keep fifth street itself on the page.
  function FifthStreet(later, params, spot, L, minWeight = 0, include = [[], []], subset = null) {
    const fall = (m, t) => { if (m < t) return 0; let w = 1; for (let i = 0; i < t; i++) w *= m - i; return w; };
    const n = new Array(13).fill(4);
    for (const u of spot.ups) for (const r of u) n[r]--;
    const unseen = n.reduce((x, y) => x + y, 0);
    const pairs = [[], []];
    for (let p = 0; p < 2; p++) {
      const keep = new Set((include[p] || []).map(r => Math.min(r[0], r[1]) + "," + Math.max(r[0], r[1])));
      const list = []; let mx = 0;
      for (let a = 0; a < 13; a++) for (let b = a; b < 13; b++) {
        const l = L[p][pairIdx(a, b)];
        if (!(l > 0) || n[a] < 1 + (a === b) || n[b] < 1) continue;
        const w = l * (a === b ? fall(n[a], 2) : n[a] * n[b]); mx = Math.max(mx, w);
        list.push({ a, b, k: pairIdx(a, b), f: l / (a === b ? 2 : 1), w });
      }
      for (const q of list) if (q.w >= minWeight * mx || keep.has(q.a + "," + q.b)) pairs[p].push(q);
      if (!pairs[p].length) throw new Error("empty range");
    }
    const n0 = pairs[0].length, n1 = pairs[1].length, np = [n0, n1];
    const K5 = new Float64Array(n0 * n1); let Z = 0;
    for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
      const t = new Array(13).fill(0); t[pairs[0][i].a]++; t[pairs[0][i].b]++; t[pairs[1][j].a]++; t[pairs[1][j].b]++;
      let w = 1; for (let r = 0; r < 13 && w > 0; r++) if (t[r]) w *= fall(n[r], t[r]);
      K5[i * n1 + j] = w; Z += pairs[0][i].f * pairs[1][j].f * w;
    }
    const norm5 = 1 / Z, norm6 = norm5 / ((unseen - 4) * (unseen - 5)), norm7 = norm6 / ((unseen - 6) * (unseen - 7));
    // trees: fifth street; one sixth-street tree per fifth-street line and first actor
    const tree5 = [], lineC = [], tree6 = [];
    function build5(g, c0, c1) {
      const id = tree5.length; tree5.push(null);
      const nd = later.nodes[g], actor = nd.actor === 0 ? spot.first : 1 - spot.first, child = [];
      for (let a = 0; a < nd.actions.length; a++) {
        const ch = nd.actions[a], c = [c0, c1], top = Math.max(c0, c1);
        if (ch === "f") { tree5.push({ actor: -1, folder: actor, c: [c0, c1] }); child.push(tree5.length - 1); continue; }
        if (ch === "b" || ch === "r") c[actor] = top + params.big_bet;
        if (ch === "c") c[actor] = top;
        if (nd.next[a] >= 0) child.push(build5(nd.next[a], c[0], c[1]));
        else { tree5.push({ actor: -1, folder: -1, line: lineC.length, c }); lineC.push(c[0]); child.push(tree5.length - 1); }
      }
      tree5[id] = { actor, actions: nd.actions, child, c: [c0, c1], folder: -1 };
      return id;
    }
    build5(0, spot.contribution, spot.contribution);
    let decisions6 = 0;
    for (let l = 0; l < lineC.length; l++) for (let f6 = 0; f6 < 2; f6++) {
      const tr = []; let dec = 0;
      const build6 = (g, c0, c1) => {
        const id = tr.length; tr.push(null);
        const nd = later.nodes[g], actor = nd.actor === 0 ? f6 : 1 - f6, myDec = dec++, child = [];
        for (let a = 0; a < nd.actions.length; a++) {
          const ch = nd.actions[a], c = [c0, c1], top = Math.max(c0, c1);
          if (ch === "f") { tr.push({ actor: -1, folder: actor, c: [c0, c1] }); child.push(tr.length - 1); continue; }
          if (ch === "b" || ch === "r") c[actor] = top + params.big_bet;
          if (ch === "c") c[actor] = top;
          if (nd.next[a] >= 0) child.push(build6(nd.next[a], c[0], c[1]));
          else { tr.push({ actor: -1, folder: -1, c }); child.push(tr.length - 1); }
        }
        tr[id] = { actor, actions: nd.actions, child, c: [c0, c1], folder: -1, dec: myDec };
        return id;
      };
      build6(0, lineC[l], lineC[l]);
      tree6[l * 2 + f6] = tr; decisions6 = dec;
    }
    // contexts: every pair of sixth cards
    const contexts = [];
    const all = [];
    for (let x = 0; x < 13; x++) for (let y = 0; y < 13; y++) if (n[x] >= 1 && n[y] >= 1 + (x === y)) all.push([x, y]);
    for (const [x, y] of subset ? subset.map(i => all[i]) : all) {
      const nn = n.slice(); nn[x]--; nn[y]--;
      const board = [[...spot.ups[0], x], [...spot.ups[1], y]];
      const k0 = boardKey(board[0]), k1 = boardKey(board[1]);
      const cx = { C: n[x] * (n[y] - (x === y)), n: nn, first6: k0 !== k1 ? (k0 < k1 ? 0 : 1) : 1 - spot.bringIn,
        ms: [], A: null, hands7: [[], []], reach: [[], []], row: [null, null], kernel: [null, null], foldKernel: [null, null], A2: [null, null], valid: [[], []] };
      const mid = new Map();
      for (let p = 0; p < 2; p++) pairs[p].forEach((q, i) => {
        if (nn[q.a] < 1 + (q.a === q.b) || nn[q.b] < 1) return;
        for (let z = 0; z < 13; z++) {
          if (nn[z] - (q.a === z) - (q.b === z) <= 0) continue;
          const r3 = [q.a, q.b, z].sort((u, v) => u - v), key = r3[0] * 169 + r3[1] * 13 + r3[2];
          let id = mid.get(key);
          if (id === undefined) { id = cx.ms.length; mid.set(key, id); const cnt = new Array(13).fill(0); for (const r of r3) cnt[r]++; cx.ms.push(cnt); }
          cx.hands7[p].push({ pair: i, m: id });
        }
      });
      const M = cx.ms.length; if (!M) continue;
      cx.A = new Float64Array(M);
      const low = [new Array(M), new Array(M)];
      for (let m = 0; m < M; m++) {
        let w = 1; for (let r = 0; r < 13; r++) if (cx.ms[m][r]) w *= fall(nn[r], cx.ms[m][r]); cx.A[m] = w;
        const rs = []; cx.ms[m].forEach((k, r) => { for (let i = 0; i < k; i++) rs.push(r); });
        for (let p = 0; p < 2; p++) low[p][m] = lowValue([...rs, ...board[p]]);
      }
      for (let p = 0; p < 2; p++) {
        const can = new Uint8Array(M); for (const h of cx.hands7[p]) can[h.m] = 1;
        cx.row[p] = new Int32Array(M).fill(-1);
        for (let m = 0; m < M; m++) if (can[m]) { cx.row[p][m] = cx.reach[p].length; cx.reach[p].push(m); }
      }
      for (let p = 0; p < 2; p++) cx.kernel[p] = removalKernel(nn, cx.reach[p].map(m => cx.ms[m]), cx.reach[p].map(m => low[p][m]), cx.reach[1 - p].map(m => cx.ms[m]), cx.reach[1 - p].map(m => low[1 - p][m]));
      const pc = [[], []];
      for (let p = 0; p < 2; p++) pairs[p].forEach((q, i) => {
        if (nn[q.a] < 1 + (q.a === q.b) || nn[q.b] < 1) return;
        const c = new Array(13).fill(0); c[q.a]++; c[q.b]++; pc[p].push(c); cx.valid[p].push(i);
      });
      for (let p = 0; p < 2; p++) {
        cx.A2[p] = new Float64Array(pairs[p].length);
        for (const i of cx.valid[p]) { const q = pairs[p][i]; cx.A2[p][i] = q.a === q.b ? fall(nn[q.a], 2) : nn[q.a] * nn[q.b]; }
        if (pc[0].length && pc[1].length) cx.foldKernel[p] = removalKernel(nn, pc[p], pc[p].map(() => 0), pc[1 - p], pc[1 - p].map(() => 0));
      }
      contexts.push(cx);
    }
    const NL = lineC.length, NC = contexts.length, stride = Math.max(n0, n1) * 3;
    const cell = (l, c, dec) => ((l * NC + c) * decisions6 + dec) * stride;
    const regret6 = new Float32Array(NL * NC * decisions6 * stride), sum6 = new Float32Array(regret6.length);
    const regret5 = tree5.map(t => t.actor >= 0 ? new Float64Array(np[t.actor] * t.actions.length) : null);
    const sum5 = tree5.map(t => t.actor >= 0 ? new Float64Array(np[t.actor] * t.actions.length) : null);
    const current = (R, off, nh, na, out) => {
      for (let h = 0; h < nh; h++) {
        let s = 0; for (let a = 0; a < na; a++) s += Math.max(0, R[off + h * na + a]);
        for (let a = 0; a < na; a++) out[h * na + a] = s > 0 ? Math.max(0, R[off + h * na + a]) / s : 1 / na;
      }
    };
    function contextPass(c, p, mineL, theirsL, weight, learn, out) {
      const cx = contexts[c], o = 1 - p, NP = np[p], NO = np[o];
      const ends = [], reach = [];
      for (let l = 0; l < NL; l++) {
        const tr = tree6[l * 2 + cx.first6];
        const fwd = (t, theirs) => {
          const nd = tr[t];
          if (nd.actor < 0) { ends.push({ l, t, fold: nd.folder >= 0 }); reach.push(theirs); return; }
          const na = nd.actions.length;
          if (nd.actor === p) { for (let a = 0; a < na; a++) fwd(nd.child[a], theirs); return; }
          const sig = new Float64Array(NO * na); current(regret6, cell(l, c, nd.dec), NO, na, sig);
          for (let a = 0; a < na; a++) { const t2 = new Float64Array(NO); for (let h = 0; h < NO; h++) t2[h] = theirs[h] * sig[h * na + a]; fwd(nd.child[a], t2); }
        };
        fwd(0, theirsL[l]);
      }
      const E = ends.length, val = new Float64Array(E * NP), fi = [], si = [];
      for (let e = 0; e < E; e++) (ends[e].fold ? fi : si).push(e);
      if (fi.length && cx.foldKernel[p]) {
        const K = fi.length, vo = cx.valid[o], vp = cx.valid[p], vin = new Float64Array(vo.length * K), res = new Float64Array(vp.length * K);
        for (let k = 0; k < K; k++) for (let j = 0; j < vo.length; j++) { const q = vo[j]; vin[j * K + k] = pairs[o][q].f * cx.A2[o][q] * reach[fi[k]][q]; }
        cx.foldKernel[p].applyBatch(vin, K, res, false);
        for (let k = 0; k < K; k++) {
          const nd = tree6[ends[fi[k]].l * 2 + cx.first6][ends[fi[k]].t], u = (nd.folder === p ? -nd.c[p] : nd.c[o]) * norm6 * cx.C;
          for (let i = 0; i < vp.length; i++) { const h = vp[i]; val[fi[k] * NP + h] = u * pairs[p][h].f * cx.A2[p][h] * res[i * K + k]; }
        }
      }
      if (si.length) {
        const K = si.length, rows = cx.reach[p], cols = cx.reach[o], vin = new Float64Array(cols.length * K), res = new Float64Array(rows.length * K), rk = new Float64Array(NO * K);
        for (let k = 0; k < K; k++) { const r = reach[si[k]]; for (let j = 0; j < NO; j++) rk[j * K + k] = r[j] * pairs[o][j].f; }
        const ocol = cx.row[o], prow = cx.row[p];
        for (const hh of cx.hands7[o]) { const d = ocol[hh.m] * K, src = hh.pair * K; for (let k = 0; k < K; k++) vin[d + k] += rk[src + k]; }
        for (let b = 0; b < cols.length; b++) { const A = cx.A[cols[b]]; for (let k = 0; k < K; k++) vin[b * K + k] *= A; }
        cx.kernel[p].applyBatch(vin, K, res, true);   // + where p wins
        for (let a = 0; a < rows.length; a++) { const A = cx.A[rows[a]]; for (let k = 0; k < K; k++) res[a * K + k] *= A; }
        for (const hh of cx.hands7[p]) { const src = prow[hh.m] * K; for (let k = 0; k < K; k++) val[si[k] * NP + hh.pair] += res[src + k]; }
        for (let k = 0; k < K; k++) {
          const nd = tree6[ends[si[k]].l * 2 + cx.first6][ends[si[k]].t], u = nd.c[0] * cx.C * norm7;
          for (let h = 0; h < NP; h++) val[si[k] * NP + h] *= u * pairs[p][h].f;
        }
      }
      let e = 0;
      for (let l = 0; l < NL; l++) {
        const tr = tree6[l * 2 + cx.first6];
        const bwd = (t, mine) => {
          const nd = tr[t];
          if (nd.actor < 0) { const k = e++; return val.subarray(k * NP, (k + 1) * NP); }
          const na = nd.actions.length, v = new Float64Array(NP);
          if (nd.actor !== p) { for (let a = 0; a < na; a++) { const cv = bwd(nd.child[a], mine); for (let h = 0; h < NP; h++) v[h] += cv[h]; } return v; }
          const off = cell(l, c, nd.dec), sig = new Float64Array(NP * na); current(regret6, off, NP, na, sig);
          const cvs = [];
          for (let a = 0; a < na; a++) {
            const m2 = new Float64Array(NP); for (let h = 0; h < NP; h++) m2[h] = mine[h] * sig[h * na + a];
            const cv = bwd(nd.child[a], m2); cvs.push(cv);
            for (let h = 0; h < NP; h++) v[h] += sig[h * na + a] * cv[h];
          }
          if (learn) for (let h = 0; h < NP; h++) for (let a = 0; a < na; a++) {
            const i = h * na + a;
            regret6[off + i] += cvs[a][h] - v[h];
            sum6[off + i] += weight * weight * mine[h] * sig[i];
          }
          return v;
        };
        const v = bwd(0, mineL[l]);
        for (let h = 0; h < NP; h++) out[l][h] += v[h];
      }
    }
    function forward5(p) {
      const o = 1 - p, NP = np[p], NO = np[o];
      const mineL = new Array(NL), theirsL = new Array(NL);
      const fwd5 = (t, mine, theirs) => {
        const nd = tree5[t];
        if (nd.actor < 0) { if (nd.folder < 0) { mineL[nd.line] = mine; theirsL[nd.line] = theirs; } return; }
        const na = nd.actions.length, nh = np[nd.actor], sig = new Float64Array(nh * na); current(regret5[t], 0, nh, na, sig);
        for (let a = 0; a < na; a++) {
          const m2 = Float64Array.from(mine), t2 = Float64Array.from(theirs), r = nd.actor === p ? m2 : t2;
          for (let h = 0; h < nh; h++) r[h] *= sig[h * na + a];
          fwd5(nd.child[a], m2, t2);
        }
      };
      fwd5(0, new Float64Array(NP).fill(1), new Float64Array(NO).fill(1));
      return { mineL, theirsL };
    }
    function contextsPass(p, mineL, theirsL, weight, learn) {
      const lineV = Array.from({ length: NL }, () => new Float64Array(np[p]));
      for (let c = 0; c < NC; c++) contextPass(c, p, mineL, theirsL, weight, learn, lineV);
      return lineV;
    }
    function backward5(p, lineV, weight, learn) {
      const o = 1 - p, NP = np[p], NO = np[o];
      const bwd5 = (t, mine, theirs) => {
        const nd = tree5[t];
        if (nd.actor < 0 && nd.folder < 0) return lineV[nd.line];
        if (nd.actor < 0) {
          const v = new Float64Array(NP);
          for (let i = 0; i < n0; i++) for (let j = 0; j < n1; j++) {
            const w = K5[i * n1 + j]; if (!w) continue;
            if (p === 0) v[i] += w * pairs[1][j].f * theirs[j]; else v[j] += w * pairs[0][i].f * theirs[i];
          }
          const u = (nd.folder === p ? -nd.c[p] : nd.c[o]) * norm5;
          for (let h = 0; h < NP; h++) v[h] *= u * pairs[p][h].f;
          return v;
        }
        const na = nd.actions.length, ap = nd.actor, nh = np[ap], sig = new Float64Array(nh * na); current(regret5[t], 0, nh, na, sig);
        const v = new Float64Array(NP);
        if (ap === p) {
          const cvs = [];
          for (let a = 0; a < na; a++) {
            const m2 = new Float64Array(nh); for (let h = 0; h < nh; h++) m2[h] = mine[h] * sig[h * na + a];
            const cv = bwd5(nd.child[a], m2, theirs); cvs.push(cv);
            for (let h = 0; h < nh; h++) v[h] += sig[h * na + a] * cv[h];
          }
          if (learn) for (let h = 0; h < nh; h++) for (let a = 0; a < na; a++) {
            const i = h * na + a; regret5[t][i] += cvs[a][h] - v[h]; sum5[t][i] += weight * weight * mine[h] * sig[i];
          }
          return v;
        }
        for (let a = 0; a < na; a++) {
          const t2 = new Float64Array(nh); for (let h = 0; h < nh; h++) t2[h] = theirs[h] * sig[h * na + a];
          const cv = bwd5(nd.child[a], mine, t2); for (let h = 0; h < NP; h++) v[h] += cv[h];
        }
        return v;
      };
      return bwd5(0, new Float64Array(NP).fill(1), new Float64Array(NO).fill(1));
    }
    const dpos = t => Math.pow(t, 1.5) / (Math.pow(t, 1.5) + 1);
    function discount5(t) { const pos = dpos(t); for (const R of regret5) if (R) for (let i = 0; i < R.length; i++) R[i] *= R[i] > 0 ? pos : 0.5; }
    function discount6(t) { const pos = dpos(t); for (let i = 0; i < regret6.length; i++) regret6[i] *= regret6[i] > 0 ? pos : 0.5; }
    function traverse(p, weight, learn) {
      const { mineL, theirsL } = forward5(p);
      return backward5(p, contextsPass(p, mineL, theirsL, weight, learn), weight, learn);
    }
    let done = 0;
    return {
      pairs, tree5,
      numContexts: all.length, forward5, contextsPass, backward5, discount5, discount6,
      solve(iterations) {
        for (let it = 0; it < iterations; it++, done++) {
          for (let p = 0; p < 2; p++) traverse(p, done + 1, true);
          discount5(done + 1); discount6(done + 1);
        }
      },
      // the same with the pairs of sixth cards on other copies (workers): parts = [{pass(p, mineL, theirsL, weight, last) -> Promise(lineV)}]
      async solveWith(parts, iterations) {
        for (let it = 0; it < iterations; it++, done++) {
          for (let p = 0; p < 2; p++) {
            const { mineL, theirsL } = forward5(p);
            const res = await Promise.all(parts.map(w => w.pass(p, mineL, theirsL, done + 1, p === 1)));
            const lineV = Array.from({ length: NL }, () => new Float64Array(np[p]));
            for (const r of res) for (let l = 0; l < NL; l++) for (let h = 0; h < np[p]; h++) lineV[l][h] += r[l][h];
            backward5(p, lineV, done + 1, true);
          }
          discount5(done + 1);
        }
      },
      get iterations() { return done; },
      valueNow() { const v = traverse(0, 1, false); let x = 0; for (const y of v) x += y; return x; },
      exportSolution() {
        return { kind: 5, tree: tree5.map(t => ({ actor: t.actor, actions: t.actions, child: t.child })), pairs: pairs.map(ps => ps.map(q => [q.a, q.b])), sum: sum5 };
      },
    };
  }
  // Likelihood of each down pair (91) of each player from their actions before street `before` (7: 3rd to 6th)
  // under the blueprint: decisions = [{s: state before the action, pl, ch}]
  // sol5: the fifth-street solution, if fifth street was solved (its strategy replaces the blueprint's there)
  function pairLikelihoods(E, decisions, floor = 1e-6, before = 7, sol5 = null) {
    const L = [new Array(91).fill(1), new Array(91).fill(1)];
    const path5 = [];
    for (const d of decisions) {
      if (d.s.street >= before) continue;
      const a = E.actions(d.s).indexOf(d.ch);
      for (let x = 0, k = 0; x < 13; x++) for (let y = x; y < 13; y++, k++) {
        const p5 = d.s.street === 5 && sol5 ? sol5.strategy(d.pl, path5, [x, y]) : null;
        L[d.pl][k] *= Math.max(p5 ? p5[a] : E.strategy(d.s, d.pl, [x, y]).p[a], floor);
      }
      if (d.s.street === 5) path5.push(d.ch);
    }
    return L;
  }
  // Solves a subgame in a Web Worker (so the page stays responsive): request = {kind: 6 or 7, later, params,
  // spot, L, include, iterations}. Resolves to a lookup (see solution). The worker runs this same engine, whose
  // source is the page's <script id="engine">. Without workers it solves on the page.
  let worker = null, nextId = 1;
  const pending = new Map();
  const solveNow = d => {
    const sg = d.kind === 5 ? FifthStreet(d.later, d.params, d.spot, d.L, d.minWeight || 0, d.include) : (d.kind === 6 ? SixthStreet : SeventhStreet)(d.later, d.params, d.spot, d.L, 1e-9, d.include);
    sg.solve(d.iterations); return sg.exportSolution();
  };
  // Fifth street on several workers: each solves a share of the pairs of sixth cards, the page does fifth street
  // (FifthStreet.solveWith). request = {kind: 5, later, params, spot, L, include, minWeight, iterations}.
  let pool5 = null;
  function makePool5() {
    const W = Math.max(1, Math.min(8, ((typeof navigator !== "undefined" && navigator.hardwareConcurrency) || 2) - 1));
    const glue = `
const store = new Map();
onmessage = e => {
  const d = e.data;
  try {
    if (d.cmd === "init5") { store.set(d.key, RazzEngine.FifthStreet(d.later, d.params, d.spot, d.L, d.minWeight || 0, d.include, d.subset)); postMessage({ id: d.id }); }
    else if (d.cmd === "pass5") { const f = store.get(d.key), r = f.contextsPass(d.p, d.mineL, d.theirsL, d.weight, true); if (d.last) f.discount6(d.weight); postMessage({ id: d.id, r }); }
    else if (d.cmd === "drop5") { store.delete(d.key); postMessage({ id: d.id }); }
  } catch (err) { postMessage({ id: d.id, error: String(err) }); }
};`;
    const url = URL.createObjectURL(new Blob([document.getElementById("engine").textContent + glue], { type: "text/javascript" }));
    return Array.from({ length: W }, () => {
      const w = new Worker(url), waiting = new Map();
      w.onmessage = e => { const p = waiting.get(e.data.id); waiting.delete(e.data.id); if (e.data.error) p.reject(new Error(e.data.error)); else p.resolve(e.data.r); };
      return { call: msg => new Promise((resolve, reject) => { const id = nextId++; waiting.set(id, { resolve, reject }); w.postMessage({ ...msg, id }); }) };
    });
  }
  async function solveFifthAsync(d) {
    if (!pool5) { try { pool5 = makePool5(); } catch (err) { pool5 = []; } }
    if (!pool5.length) return solution(solveNow(d));   // no workers: on the page
    const coord = FifthStreet(d.later, d.params, d.spot, d.L, d.minWeight || 0, d.include, []);
    const W = pool5.length, N = coord.numContexts, key = nextId++;
    await Promise.all(pool5.map((w, k) => { const subset = []; for (let i = k; i < N; i += W) subset.push(i);
      return w.call({ cmd: "init5", key, later: d.later, params: d.params, spot: d.spot, L: d.L, minWeight: d.minWeight || 0, include: d.include, subset }); }));
    try {
      await coord.solveWith(pool5.map(w => ({ pass: (p, mineL, theirsL, weight, last) => w.call({ cmd: "pass5", key, p, mineL, theirsL, weight, last }) })), d.iterations);
    } finally { pool5.forEach(w => w.call({ cmd: "drop5", key })); }
    return solution(coord.exportSolution());
  }
  function solveAsync(request) {
    if (request.kind === 5) return solveFifthAsync(request);
    try {
      if (!worker) {
        const glue = "\nonmessage = e => { try { postMessage({ id: e.data.id, sol: RazzEngine.solveNow(e.data) }); } catch (err) { postMessage({ id: e.data.id, error: String(err) }); } };";
        worker = new Worker(URL.createObjectURL(new Blob([document.getElementById("engine").textContent + glue], { type: "text/javascript" })));
        worker.onmessage = e => { const p = pending.get(e.data.id); pending.delete(e.data.id); if (e.data.error) p.reject(new Error(e.data.error)); else p.resolve(solution(e.data.sol)); };
      }
      const id = nextId++;
      return new Promise((resolve, reject) => { pending.set(id, { resolve, reject }); worker.postMessage({ ...request, id }); });
    } catch (err) {
      return new Promise((resolve, reject) => setTimeout(() => { try { resolve(solution(solveNow(request))); } catch (e) { reject(e); } }, 30));
    }
  }
  return { create, pairIdx, lowValue, lowName, SeventhStreet, SixthStreet, FifthStreet, solution, solveNow, solveAsync, pairLikelihoods };
})();
if (typeof module !== 'undefined') module.exports = RazzEngine;
