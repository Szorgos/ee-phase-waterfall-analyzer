#pragma once
/**
 * @file load_advisor_result.hpp
 * @brief A terhelés-tanácsadó parancsainak eredménye. Külön fejlécben, hogy a motor oldali vezérlő
 *        (load_advisor_engine.hpp) és a tesztje a WebSocket-híd nélkül is használhassa; a híd (ws_bridge.hpp) innen veszi.
 */

namespace ee_analyzer {

/** A terhelés-tanácsadó parancsainak eredménye (BridgeCallbacks::loadAdvisorCommand / loadAdvisorPoll). */
struct LoadAdvisorResult {
    enum class Code { Ok, NotOffered, Busy, Failed };
    Code code = Code::Ok;
    bool optsChanged = false;    // a hangopciók változtak: a többi kliens is `audio_opts`-ot kap
    bool paramsChanged = false;  // a fokozat mentett mezői változtak: `state`-szinkron is megy
};

} // namespace ee_analyzer
