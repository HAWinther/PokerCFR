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
  return { create, pairIdx, lowValue, lowName };
})();
if (typeof module !== 'undefined') module.exports = RazzEngine;
