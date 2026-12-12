// Includes every header a second time in another translation unit.
// If a header defines a non-inline function or variable, linking the test runner fails.
#include "CFR.h"
#include "CFRToyGames.h"
#include "MCCFR.h"
#include "MCCFRToyGames.h"
#include "BestResponse.h"
#include "RazzCFR.h"
#include "RazzMCCFR.h"
#include "RazzFullMCCFR.h"
#include "RazzSubgame.h"
#include "RankRemovalKernel.h"
#include "RazzSubgame6.h"
#include "RazzSubgame5.h"
#include "RazzResolve.h"
#include "RazzMulti.h"
#include "RazzMultiMCCFR.h"
#include "Taiwanese.h"
#include "TaiwaneseIndex.h"
#include "TaiwaneseBaseline.h"
#include "TaiwaneseCanonicalGame.h"
#include "TaiwaneseMCCFR.h"
#include "TestsCFR.h"
#include "TestsRazzMulti.h"

int second_translation_unit_check() {
  RAZZ::RazzFullParams p;
  RAZZ::RazzMultiGame g(p, 3);
  return g.players() == 3 ? 1 : 0;
}
