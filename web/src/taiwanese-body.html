<section class="tw-app" id="taiwanese-trainer" data-worker="taiwanese/worker.js" data-manifest="taiwanese-data/manifest.json" aria-label="Taiwanese poker trainer">
  <header class="tw-intro">
    <h1>Taiwanese poker trainer</h1>
    <p>Split seven cards into a one-card top, two-card middle and four-card bottom. Choose your arrangement before the two boards are revealed.</p>
  </header>
  <section class="tw-panel tw-mode" aria-label="Strategy">
    <div><strong id="tw-mode">Demo: random opponent</strong><p id="tw-model-detail">No trained strategy is loaded. Demo feedback is against a random arrangement, not a GTO strategy.</p></div>
    <div class="tw-load-actions"><button id="tw-load-remote" disabled>Checking strategy availability…</button><label class="tw-file-label">Load local strategy<input id="tw-files" type="file" accept=".json,.bin" multiple></label></div>
    <p id="tw-load-status" class="tw-muted" role="status">The final strategy can be installed later without rebuilding the trainer.</p>
  </section>
  <div class="tw-controls"><label>Practice a hand<input id="tw-custom" type="text" placeholder="As Ah 2s 2h 3s 3h Kd" autocomplete="off" spellcheck="false"></label><button id="tw-use" class="tw-secondary">Use hand</button></div>
  <section class="tw-panel tw-play-area" aria-label="Your arrangement and table">
    <div class="tw-table-toolbar"><h2>The table</h2><button id="tw-clear" type="button" class="tw-secondary" title="Clear the arrangement and keep your seven cards">Clear</button><button id="tw-add-opponent" class="tw-secondary">+ Add opponent</button><span id="tw-seat-count" class="tw-muted"></span></div>
    <div class="tw-scoreboard" role="group" aria-label="Running score">
      <div><span class="tw-scoreboard-label">Running score</span><span id="tw-session" class="tw-muted">0 hands played</span></div>
      <div><span class="tw-scoreboard-label">You</span><strong id="tw-total">0</strong></div>
      <div><span class="tw-scoreboard-label">Opponents combined</span><strong id="tw-opponents-total">0</strong></div>
      <button id="tw-reset-score" type="button" class="tw-secondary">Reset score</button>
    </div>
    <p id="tw-multiway-note" class="tw-muted" hidden>Three-player practice: scores, including scoop bonuses, are added separately against each opponent. Under these rules, a heads-up equilibrium also applies multiway. The trained strategy remains approximate.</p>
    <div class="tw-table" aria-label="Poker table">
      <div id="tw-opponent-seats" class="tw-opponent-seats"></div>
      <div class="tw-boards"><div><h3>Board 1</h3><div id="tw-board-0" class="tw-row"></div></div><div><h3>Board 2</h3><div id="tw-board-1" class="tw-row"></div></div></div>
      <section class="tw-seat tw-hero" aria-label="Your table arrangement"><h3>You</h3><div class="tw-arrangement tw-pyramid"><div><h3>Top · 1</h3><div id="tw-top" class="tw-row"></div></div><div><h3>Middle · 2</h3><div id="tw-middle" class="tw-row"></div></div><div><h3>Bottom · 4</h3><div id="tw-bottom" class="tw-row"></div></div></div><div id="tw-hero-score" class="tw-seat-score" hidden></div></section>
    </div>
    <div class="tw-hand-box">
      <div class="tw-step"><h2>Your seven cards</h2><button id="tw-new">New hand</button></div><p id="tw-instruction" class="tw-muted">Choose your top card.</p>
      <div id="tw-hand" class="tw-seven" aria-label="Choose cards for your arrangement"></div>
      <div class="tw-placement" role="group" aria-label="Place cards in"><button id="tw-place-top" class="tw-secondary" aria-pressed="true">Choose top · 1</button><button id="tw-place-middle" class="tw-secondary" aria-pressed="false">Choose middle · 2</button><span class="tw-muted">The remaining four go on the bottom.</span></div>
    </div>
    <p id="tw-outcome" class="tw-outcome">Boards and opponent cards stay hidden until you commit.</p>
    <div class="tw-submit"><button id="tw-submit" disabled>Play and review</button><button id="tw-cancel" class="tw-secondary" hidden>Cancel calculation</button><label>Feedback samples<select id="tw-samples"><option value="128,512">Quick · 128 + 512</option><option value="500,2000">Detailed · 500 + 2,000</option></select></label></div>
    <p id="tw-progress" class="tw-muted" role="status" aria-live="polite"></p>
  </section>
  <section id="tw-feedback" class="tw-panel" hidden aria-label="Decision feedback">
    <h2>GTO solution</h2><button type="button" id="tw-verdict" class="tw-verdict" disabled></button>
    <div class="tw-muted">
      <p><strong>Good enough:</strong> the estimates do not establish that your arrangement is a mistake. <strong>It may still be a poor arrangement.</strong> The search may have missed a better option, or the estimated difference may be too uncertain to distinguish. More samples can change the verdict.</p>
      <p><strong>Mistake:</strong> the displayed alternative has a higher estimated EV, with an advantage larger than the approximate 95% Monte Carlo error margin. This is evidence of a mistake against the opponent model being used, rather than a mathematical proof.</p>
    </div>
    <div id="tw-ev" class="tw-ev-grid"></div><div id="tw-comparison"></div>
    <p class="tw-muted">The GTO arrangement shown is estimated against the loaded opponent model, using one sample to search and fresh deals to check. Demo mode uses random opponents. Error bars are approximate 95% Monte Carlo intervals for sampling uncertainty; they do not bound strategy approximation or search error. Close results need more samples; strategy frequency alone does not make a decision a mistake.</p>
    <div id="tw-suggestions" hidden><h3>Trained strategy suggestions</h3><p id="tw-retained" class="tw-muted"></p><div id="tw-suggestion-list" class="tw-suggestion-list"></div></div>
  </section>
  <p id="tw-error" class="tw-error" role="alert" hidden></p>
  <details id="tw-rules" class="tw-panel tw-rules"><summary>Rules and what the trainer measures</summary><p>On each board, the top uses the best five cards from its one card plus the board; the middle uses the best five from two cards plus the board. The bottom is Omaha: exactly two of its four cards and three board cards. There is no row-order or foul restriction in this model.</p><p>Top, middle and bottom score 1, 2 and 3 points on each board. Tied rows score zero. Winning all six rows adds an eight-point scoop; losing all six loses eight more. Both boards use the same arrangement. With two opponents, each pair is scored separately, including scoops, and your two scores are added. Each opponent uses the same private-hand policy. Because scores add pairwise and no other cards are exposed before setting, a symmetric heads-up equilibrium also gives a multiway equilibrium. Hidden card-removal correlations affect joint outcomes, not the pairwise expected values. The trained and compressed strategy remains approximate; possible errors in total points can add across opponents. Jokers and betting are not included.</p><p>The trained mode uses a top-four approximation to an average strategy. Suit-equivalent arrangements share their group probability. Feedback estimates the value of all 105 arrangements against this compressed opponent, not against a certified equilibrium. Realised showdown points and decision quality are separate.</p><p>Calculations run on your device, in a background worker. A complete strategy download is about 46 MiB; demo mode needs no strategy download.</p></details>
  <noscript>This trainer needs JavaScript.</noscript>
</section>
