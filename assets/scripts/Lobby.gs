package AlphaGame;

import AlphaEngine;
import lang;

// =============================================================================
// Lobby.gs — the lobby's DATA and its offline simulation: party, friends, invites, join code, game mode.
// A HELPER script (plain class, not a NodeScript; compiled with the other scripts, never attached), used as Lobby.X() by
// LobbyScreen.gs and LobbyStage.gs. There is no native lobby code.
//
// IMPORTANT: the engine has no network layer yet, so this is an OFFLINE SIMULATION with the shape a real backend
// would have: friends are seeded placeholders, an invited online friend "accepts" after a short delay and readies up,
// an incoming invite shows up now and then. To go online, replace the bodies below with calls to your own network
// binding; the screen scripts only ever use this API.
// The RULES (who may start, hints, leader-only actions, default name) are LobbyScreen.gs.
//
// Records are STRUCTS (PartyMember, Friend) held in arrays; the fixed sets of values are ENUMS (GameMode, FriendState).
// =============================================================================
public enum GameMode {
    TeamDeathmatch,
    FreeForAll,
    TrainingVsAI
}

public enum FriendState {
    Offline,
    Online,
    InMatch
}

// one slot of the party (slot 0 = you, or the leader you joined)
public struct PartyMember {
    public string Name;
    public int Level;
    public int Team;
    public bool Ready;
    public bool Leader;
    public bool Local;
    public float ReadyTimer;      // a simulated player readies up after this long (< 0 = n/a)
};

public struct Friend {
    public string Name;
    public int Level;
    public FriendState Status;
    public bool Invited;
    public float Timer;
};

public class Lobby {
    public static int MaxParty = 4;
    public static int MaxFriends = 8;
    public static int MaxInvites = 3;
    public static int ModeCount = 3;

    private static int partyCount = 0;
    private static PartyMember[] party = new PartyMember[4];
    private static Friend[] friends = new Friend[8];

    // incoming invites
    private static int inviteCount = 0;
    private static string[] inviteName = new string[3];

    private static string code = "";
    private static string message = "";
    private static GameMode mode = GameMode.TeamDeathmatch;
    private static float inviteArrive = 9.0;
    private static bool inited = false;

    private static void Say(string m) { message = m; }

    private static void EnsureInit() {
        if (!inited) { Reset(); }
    }

    private static PartyMember Member(string name, int level, int team, bool ready, bool leader, bool local, float readyTimer) {
        return PartyMember{name, level, team, ready, leader, local, readyTimer};
    }

    private static void Seed(int i, string name, int level, FriendState status) {
        friends[i] = Friend{name, level, status, false, 0.0};
    }

    // fresh lobby: just you, leader, team 1, not ready
    public static void Reset() {
        inited = true;
        partyCount = 1;
        party[0] = Member("", 1, 1, false, true, true, -1.0);
        inviteCount = 0;
        message = "";

        Seed(0, "Rook",    14, FriendState.Online);
        Seed(1, "Nova",    9,  FriendState.Online);
        Seed(2, "Vex",     22, FriendState.InMatch);
        Seed(3, "Kestrel", 5,  FriendState.Offline);
        Seed(4, "Ash",     31, FriendState.Online);
        Seed(5, "Mira",    12, FriendState.Offline);
        Seed(6, "Dune",    18, FriendState.Online);
        Seed(7, "Quill",   7,  FriendState.Online);

        code = MakeCode();
        mode = GameMode.TeamDeathmatch;
        inviteArrive = 9.0;
    }

    private static string MakeCode() {
        string alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        string c = "";
        for (int i = 0; i < 6; i++) {
            int k = (int)(Random.Value() * 31.99);
            c += alphabet.Substring(k, k + 1);       // Substring(start, end): end is an index, not a length
        }
        return c;
    }

    private static int LessPopulatedTeam() {
        int a = 0;
        int b = 0;
        for (int i = 0; i < partyCount; i++) {
            if (party[i].Team == 1) { a++; } else { b++; }
        }
        if (a <= b) { return 1; }
        return 2;
    }

    private static int LocalIndex() {
        for (int i = 0; i < partyCount; i++) {
            if (party[i].Local) { return i; }
        }
        return 0;
    }

    // advances the simulated friends / invites; call every frame
    public static void Tick(float dt) {
        EnsureInit();
        for (int i = 0; i < MaxFriends; i++) {
            if (!friends[i].Invited) { continue; }
            friends[i].Timer = friends[i].Timer - dt;
            if (friends[i].Timer > 0.0) { continue; }
            friends[i].Invited = false;
            if (friends[i].Status != FriendState.Online) { Say(friends[i].Name + " is not available"); continue; }
            if (partyCount >= MaxParty) { Say("Party is full"); continue; }
            int s = partyCount;
            party[s] = Member(friends[i].Name, friends[i].Level, LessPopulatedTeam(), false, false, false, 1.5 + Random.Value() * 3.0);
            partyCount++;
            Say(friends[i].Name + " joined the party");
        }
        for (int i = 0; i < partyCount; i++) {            // simulated players ready up
            if (party[i].Local || party[i].Ready || party[i].ReadyTimer <= 0.0) { continue; }
            party[i].ReadyTimer = party[i].ReadyTimer - dt;
            if (party[i].ReadyTimer <= 0.0) { party[i].Ready = true; Say(party[i].Name + " is ready"); }
        }
        inviteArrive -= dt;                        // now and then a friend invites you
        if (inviteArrive <= 0.0) {
            inviteArrive = 25.0 + Random.Value() * 20.0;
            if (inviteCount < MaxInvites && partyCount == 1) {
                for (int i = 0; i < MaxFriends; i++) {
                    if (friends[i].Status != FriendState.Online || friends[i].Invited) { continue; }
                    bool dup = false;
                    for (int j = 0; j < inviteCount; j++) { if (inviteName[j] == friends[i].Name) { dup = true; } }
                    if (!dup) {
                        inviteName[inviteCount] = friends[i].Name;
                        inviteCount++;
                        Say(friends[i].Name + " invited you to a party");
                        break;
                    }
                }
            }
        }
    }

    // one-shot status line for a toast ("" when none)
    public static string ConsumeMessage() {
        string m = message;
        message = "";
        return m;
    }

    // ── party ──
    public static int PartySize() { EnsureInit(); return partyCount; }
    public static int PartyMax() { return MaxParty; }
    public static string SlotName(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return ""; } return party[i].Name; }
    public static int SlotLevel(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return 0; } return party[i].Level; }
    public static int SlotTeam(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return 0; } return party[i].Team; }
    public static bool SlotReady(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return false; } return party[i].Ready; }
    public static bool SlotLeader(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return false; } return party[i].Leader; }
    public static bool SlotLocal(int i) { EnsureInit(); if (i < 0 || i >= partyCount) { return false; } return party[i].Local; }
    public static bool IsLeader() { EnsureInit(); return party[LocalIndex()].Leader; }

    private static void RemoveSlot(int i) {
        for (int k = i; k < partyCount - 1; k++) { party[k] = party[k + 1]; }
        partyCount--;
    }

    // never yourself, never slot 0 (the permission to kick is LobbyScreen.gs)
    public static bool Kick(int i) {
        EnsureInit();
        if (i <= 0 || i >= partyCount || party[i].Local) { return false; }
        Say(party[i].Name + " was removed");
        RemoveSlot(i);
        return true;
    }

    // drop back to a solo party
    public static void Leave() {
        EnsureInit();
        if (partyCount <= 1) { return; }
        PartyMember me = party[LocalIndex()];
        partyCount = 1;
        party[0] = Member(me.Name, me.Level, me.Team, false, true, true, -1.0);
        Say("You left the party");
    }

    // ── you ──
    public static string LocalName() { EnsureInit(); return party[LocalIndex()].Name; }
    public static void SetLocalName(string n) { EnsureInit(); party[LocalIndex()].Name = n; }
    public static int LocalLevel() { EnsureInit(); return party[LocalIndex()].Level; }
    public static int Team() { EnsureInit(); return party[LocalIndex()].Team; }
    public static void SetTeam(int t) { EnsureInit(); if (t != 1 && t != 2) { return; } party[LocalIndex()].Team = t; }
    public static bool Ready() { EnsureInit(); return party[LocalIndex()].Ready; }
    public static void SetReady(bool r) { EnsureInit(); party[LocalIndex()].Ready = r; }

    // ── mode ──
    public static GameMode Mode() { EnsureInit(); return mode; }
    public static string ModeName() {
        EnsureInit();
        if (mode == GameMode.TeamDeathmatch) { return "Team Deathmatch"; }
        if (mode == GameMode.FreeForAll) { return "Free For All"; }
        return "Training vs AI";
    }
    public static void CycleMode() { EnsureInit(); mode = (GameMode)(((int)mode + 1) % ModeCount); }

    // ── friends ──
    public static int FriendCount() { EnsureInit(); return MaxFriends; }
    public static string FriendName(int i) { EnsureInit(); if (i < 0 || i >= MaxFriends) { return ""; } return friends[i].Name; }
    public static int FriendLevel(int i) { EnsureInit(); if (i < 0 || i >= MaxFriends) { return 0; } return friends[i].Level; }
    public static FriendState FriendStatus(int i) { EnsureInit(); if (i < 0 || i >= MaxFriends) { return FriendState.Offline; } return friends[i].Status; }
    public static bool FriendInvited(int i) { EnsureInit(); if (i < 0 || i >= MaxFriends) { return false; } return friends[i].Invited; }
    public static bool InviteFriend(int i) {
        EnsureInit();
        if (i < 0 || i >= MaxFriends) { return false; }
        if (friends[i].Status != FriendState.Online) {
            if (friends[i].Status == FriendState.InMatch) { Say(friends[i].Name + " is in a match"); } else { Say(friends[i].Name + " is offline"); }
            return false;
        }
        if (friends[i].Invited) { Say($"Invite already sent to {friends[i].Name}"); return false; }
        if (partyCount >= MaxParty) { Say("Party is full"); return false; }
        friends[i].Invited = true;
        friends[i].Timer = 1.5 + Random.Value() * 2.5;
        Say($"Invite sent to {friends[i].Name}");
        return true;
    }

    // ── incoming invites ──
    public static int InviteCount() { EnsureInit(); return inviteCount; }
    public static string InviteFrom(int i) { EnsureInit(); if (i < 0 || i >= inviteCount) { return ""; } return inviteName[i]; }

    private static void RemoveInvite(int i) {
        for (int k = i; k < inviteCount - 1; k++) { inviteName[k] = inviteName[k + 1]; }
        inviteCount--;
    }

    // join their party: you become a member of a 2-person party led by them
    public static bool AcceptInvite(int i) {
        EnsureInit();
        if (i < 0 || i >= inviteCount) { return false; }
        string from = inviteName[i];
        RemoveInvite(i);
        PartyMember me = party[LocalIndex()];
        int leadLevel = 10;
        for (int f = 0; f < MaxFriends; f++) { if (friends[f].Name == from) { leadLevel = friends[f].Level; } }
        party[0] = Member(from, leadLevel, 1, true, true, false, -1.0);
        party[1] = Member(me.Name, me.Level, 1, false, false, true, -1.0);
        partyCount = 2;
        Say($"Joined {from}'s party");
        return true;
    }
    public static void DeclineInvite(int i) { EnsureInit(); if (i >= 0 && i < inviteCount) { RemoveInvite(i); } }

    // ── code ──
    public static string InviteCode() { EnsureInit(); return code; }
    public static bool JoinCode(string c) {
        EnsureInit();
        if (c.Length() != 6) { Say("Codes are 6 characters"); return false; }
        if (c == code) { Say("That is your own code"); return false; }
        Say($"No party found for code {c}");       // offline: nothing to look the code up against
        return false;
    }
}
