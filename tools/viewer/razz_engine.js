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
        const key = (bucket * 26 + bc26(mine[0], mine[1])) * 26 + bc26(theirs[0], theirs[1]);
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
          R[h * na + a] = Math.max(0, R[h * na + a] + cv[a][h] - v[h]);
          S[h * na + a] += weight * mine[h] * sigma[h * na + a];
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
        for (let it = 0; it < iterations; it++, done++)
          for (let p = 0; p < 2; p++) cfr(0, p, new Float64Array(hands[p].length).fill(1), new Float64Array(hands[1 - p].length).fill(1), done + 1);
      },
      get iterations() { return done; },
      // average strategy of player pl holding the three hidden ranks at a seventh-street graph node (null: not in the range)
      strategy(pl, graphNode, hidden) {
        const t = byGraph.get(graphNode); if (t === undefined || tree[t].actor !== pl) return null;
        const k = index[pl].get([...hidden].sort((a, b) => a - b).join(",")); if (k === undefined) return null;
        const na = tree[t].actions.length, S = sum[t]; let s = 0; const out = [];
        for (let a = 0; a < na; a++) s += S[k * na + a];
        for (let a = 0; a < na; a++) out.push(s > 0 ? S[k * na + a] / s : 1 / na);
        return out;
      },
    };
  }
  // Likelihood of each down pair (91) of each player from their actions on 3rd to 6th street under the
  // blueprint: decisions = [{s: state before the action, pl, ch}]
  function pairLikelihoods(E, decisions, floor = 1e-6) {
    const L = [new Array(91).fill(1), new Array(91).fill(1)];
    for (const d of decisions) {
      if (d.s.street >= 7) continue;
      const a = E.actions(d.s).indexOf(d.ch);
      for (let x = 0, k = 0; x < 13; x++) for (let y = x; y < 13; y++, k++) L[d.pl][k] *= Math.max(E.strategy(d.s, d.pl, [x, y]).p[a], floor);
    }
    return L;
  }
  return { create, pairIdx, lowValue, lowName, SeventhStreet, pairLikelihoods };
})();
if (typeof module !== 'undefined') module.exports = RazzEngine;
