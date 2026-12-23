package AlphaGame;

import AlphaEngine;

// =============================================================================
// GameState.gs — which phase the game is in. An ENUM (this file declares no class, so it is a type file: compiled with
// everything else, usable from any script, never attached to a node). The current value lives in Session.State:
//     Session.State = GameState.Match;      if (Session.State == GameState.Lobby) { ... }
//   Lobby       the lobby screen: party, team, ready (LobbyScreen.gs sets it)
//   Match       a match is running (LobbyScreen.gs sets it on START)
//   MatchOver   the match has ended (set it from your own match rules; nothing in the shipped game ends a match yet)
// =============================================================================
public enum GameState {
    Lobby,
    Match,
    MatchOver
}
