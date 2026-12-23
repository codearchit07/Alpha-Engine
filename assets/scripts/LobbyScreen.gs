package AlphaGame;

import AlphaEngine;

// =============================================================================
// LobbyScreen.gs — the multiplayer lobby: party slots, team, ready, game mode, friends, invites, codes.
//
// THE LOBBY RULES LIVE HERE (not in C++): who may start and what the START button says, who may invite / kick /
// change the mode, the default player name, and what START does (sound, music switch, load the World scene).
// Lobby.gs holds the data; native only builds the widgets and provides the generic actions this script calls
// (SceneManager.LoadSceneAsync, Audio.Play, Audio.StopLoop / StartLoop). This script belongs to the Lobby scene.
//
// Attached by the scene file: a <Script alpha:src="res://scripts/LobbyScreen.gsrc"/> on the node.
//   ("Create": true makes a plain script-host node named "Lobby" — the lobby has no scene object.)
//
// The widgets are XML (ui/lobby.xml, this scene's <Canvas>) and bound here by id with GetComponent<T>().
// The data is the Lobby.* API (Lobby.gs). NOTE: there is no network layer yet, so
// friends / joins / invites are an offline simulation behind that API — when real networking
// lands, only Lobby.gs changes; this script and the UI stay as they are.
//
// (Named LobbyScreen, not Lobby: a script class shares its file name, and `Lobby` is the data helper, Lobby.gs.)
// Events are polled once per frame: btn.ConsumeClick().
// =============================================================================
public class LobbyScreen : NodeScript {
    private int MaxParty = 4;
    private int MaxFriends = 8;
    private int MaxInvites = 3;

    // ── bound widgets ────────────────────────────────────────────────────────
    private Button modeBtn;
    private TextView codeText;
    private TextView userNameText;
    private TextView levelText;
    private TextView partyTitle;
    private Button teamA;
    private Button teamB;
    private Button readyBtn;
    private Button leaveBtn;
    private Button startBtn;
    private Button joinBtn;
    private EditText joinInput;
    private TextView invitesHeader;
    private TextView coinsText;
    private Button navTeam;                  // the side rail: show / hide the team panel and the friends panel
    private Button navFriends;
    private Layout teamPanel;
    private Layout friendsPanel;
    private bool teamShown = true;
    private bool friendsShown = true;
    private Button[] kick = new Button[4];
    private Layout[] slotCard = new Layout[4];
    private TextView[] slotName = new TextView[4];
    private TextView[] slotInfo = new TextView[4];
    private TextView[] slotState = new TextView[4];
    private Layout[] friendRow = new Layout[8];
    private TextView[] friendName = new TextView[8];
    private TextView[] friendStatus = new TextView[8];
    private Button[] friendInvite = new Button[8];
    private Layout[] inviteRow = new Layout[3];
    private TextView[] inviteText = new TextView[3];
    private Button[] inviteAccept = new Button[3];
    private Button[] inviteDecline = new Button[3];

    // ── rules / tuning ───────────────────────────────────────────────────────
    private string defaultName = "Player";         // shown until the player has a profile name
    private string lobbyMusic = "audio/lobby_music.wav";   // the lobby loop
    private float lobbyMusicVolume = 0.7;
    private string matchMusic = "";                        // no match music yet (an empty name plays nothing)
    private string matchScene = "World";           // the scene START loads (scenes.json); its own UI screen is shown when it is ready

    private float refreshTimer = 0.0;
    private float refreshEvery = 0.1;     // widgets are refreshed 10x/s and right after any tap
    private bool bound = false;

    public void Awake() {
        modeBtn = GetComponent<Button>("lobby-mode");
        codeText = GetComponent<TextView>("lobby-code");
        userNameText = GetComponent<TextView>("lobby-username");
        levelText = GetComponent<TextView>("lobby-level");
        partyTitle = GetComponent<TextView>("party-title");
        teamA = GetComponent<Button>("lobby-team-a");
        teamB = GetComponent<Button>("lobby-team-b");
        readyBtn = GetComponent<Button>("lobby-ready");
        leaveBtn = GetComponent<Button>("lobby-leave");
        startBtn = GetComponent<Button>("lobby-start");
        joinBtn = GetComponent<Button>("join-code-btn");
        joinInput = GetComponent<EditText>("join-code-input");
        invitesHeader = GetComponent<TextView>("invites-header");
        coinsText = GetComponent<TextView>("lobby-coins");
        navTeam = GetComponent<Button>("lobby-nav-team");
        navFriends = GetComponent<Button>("lobby-nav-friends");
        teamPanel = GetComponent<Layout>("team-panel");
        friendsPanel = GetComponent<Layout>("friends-panel");

        for (int i = 0; i < MaxParty; i++) {
            kick[i] = GetComponent<Button>($"party-kick-{i}");
            slotCard[i] = GetComponent<Layout>($"party-slot-{i}");
            slotName[i] = GetComponent<TextView>($"party-name-{i}");
            slotInfo[i] = GetComponent<TextView>($"party-info-{i}");
            slotState[i] = GetComponent<TextView>($"party-state-{i}");
        }
        for (int i = 0; i < MaxFriends; i++) {
            friendRow[i] = GetComponent<Layout>($"friend-row-{i}");
            friendName[i] = GetComponent<TextView>($"friend-name-{i}");
            friendStatus[i] = GetComponent<TextView>($"friend-status-{i}");
            friendInvite[i] = GetComponent<Button>($"friend-invite-{i}");
        }
        for (int i = 0; i < MaxInvites; i++) {
            inviteRow[i] = GetComponent<Layout>($"invite-row-{i}");
            inviteText[i] = GetComponent<TextView>($"invite-text-{i}");
            inviteAccept[i] = GetComponent<Button>($"invite-accept-{i}");
            inviteDecline[i] = GetComponent<Button>($"invite-decline-{i}");
        }
        // everything the screen needs must exist; if one id is missing GetComponent already logged which
        bound = modeBtn != null && readyBtn != null && startBtn != null && partyTitle != null;
        Debug.Warn($"LobbyScreen: awake, views bound = {bound}");
        if (!bound) { Debug.Error("LobbyScreen.gs: lobby widgets not found - is the lobby screen built before scripts start?"); }
    }

    public void Start() {
        if (!bound) { return; }
        if (Lobby.LocalName() == "") { Lobby.SetLocalName(defaultName); }
        Session.State = GameState.Lobby;
        // the lobby music (also when coming back from a match: the match music stops)
        Audio.StopLoop(matchMusic);
        Audio.StartLoop(lobbyMusic, lobbyMusicVolume);        // the lobby loop (a no-op when it is already playing)
        Refresh();
        Session.SceneReady = true;          // the lobby is built and refreshed: the loading screen may go
    }

    // ── rules ────────────────────────────────────────────────────────────────
    // the leader may start once every other member is ready
    private int NotReadyCount() {
        int waiting = 0;
        for (int i = 0; i < Lobby.PartySize(); i++) {
            if (!Lobby.SlotLocal(i) && !Lobby.SlotReady(i)) { waiting++; }
        }
        return waiting;
    }

    private bool CanStart() {
        return Lobby.IsLeader() && NotReadyCount() == 0;
    }

    private string StartHint() {
        if (!Lobby.IsLeader()) { return "WAITING FOR LEADER"; }
        int waiting = NotReadyCount();
        if (waiting == 0) { return "START"; }
        return $"WAITING ({waiting} NOT READY)";
    }

    private void StartMatch() {
        Debug.Warn($"START tapped: leader={Lobby.IsLeader()} notReady={NotReadyCount()} loading={SceneManager.IsLoading()}");
        if (!CanStart()) { UI.Toast(StartHint()); return; }
        if (SceneManager.IsLoading()) { return; }                    // START was tapped twice
        Audio.StopLoop(lobbyMusic);
        Audio.StartLoop(matchMusic, 0.5);
        Session.State = GameState.Match;
        int op = Scenes.LoadAsync(matchScene, SceneMode.Single);   // loading screen + progress bar, then the World scene
        Debug.Warn($"START: load of '{matchScene}' requested, operation {op} (0 = unknown scene)");
    }

    public void Update(float dt) {
        if (!bound) { return; }
        if (UI.CurrentScreen() != "lobby") { return; }   // the match HUD is showing

        Lobby.Tick(dt);          // advances the simulated friends / invites
        bool tapped = HandleTaps();

        string msg = Lobby.ConsumeMessage();
        if (msg != "") { UI.Toast(msg); tapped = true; }

        refreshTimer += dt;
        if (tapped || refreshTimer >= refreshEvery) {
            refreshTimer = 0.0;
            Refresh();
        }
    }

    // ── input ────────────────────────────────────────────────────────────────
    private bool HandleTaps() {
        bool any = false;

        if (modeBtn.ConsumeClick()) {
            if (Lobby.IsLeader()) { Lobby.CycleMode(); } else { UI.Toast("Only the party leader can change the mode"); }
            any = true;
        }
        if (startBtn.ConsumeClick()) { StartMatch(); any = true; }
        if (navTeam != null && navTeam.ConsumeClick() && teamPanel != null) {
            teamShown = !teamShown;
            teamPanel.Visible = teamShown;
            any = true;
        }
        if (navFriends != null && navFriends.ConsumeClick() && friendsPanel != null) {
            friendsShown = !friendsShown;
            friendsPanel.Visible = friendsShown;
            any = true;
        }
        if (teamA.ConsumeClick()) { Lobby.SetTeam(1); any = true; }
        if (teamB.ConsumeClick()) { Lobby.SetTeam(2); any = true; }
        if (readyBtn.ConsumeClick()) { Lobby.SetReady(!Lobby.Ready()); any = true; }
        if (leaveBtn.ConsumeClick()) { Lobby.Leave(); any = true; }
        if (joinBtn.ConsumeClick()) {
            if (Lobby.JoinCode(joinInput.Text)) { joinInput.Text = ""; }
            any = true;
        }
        for (int i = 0; i < MaxParty; i++) {
            if (kick[i].ConsumeClick()) {
                if (Lobby.IsLeader()) { Lobby.Kick(i); } else { UI.Toast("Only the party leader can remove players"); }
                any = true;
            }
        }
        for (int i = 0; i < MaxFriends; i++) {
            if (friendInvite[i].ConsumeClick()) {
                if (Lobby.IsLeader()) { Lobby.InviteFriend(i); } else { UI.Toast("Only the party leader can invite"); }
                any = true;
            }
        }
        for (int i = 0; i < MaxInvites; i++) {
            if (inviteAccept[i].ConsumeClick()) { Lobby.AcceptInvite(i); any = true; }
            else {
                if (inviteDecline[i].ConsumeClick()) { Lobby.DeclineInvite(i); any = true; }
            }
        }
        return any;
    }

    // ── view refresh ─────────────────────────────────────────────────────────
    private void Refresh() {
        bool leader = Lobby.IsLeader();
        int size = Lobby.PartySize();

        userNameText.Text = Lobby.LocalName();
        levelText.Text = "LV " + Lobby.LocalLevel();
        codeText.Text = "CODE " + Lobby.InviteCode();
        modeBtn.Label = Lobby.ModeName();
        partyTitle.Text = "PARTY " + size + "/" + Lobby.PartyMax();

        // team + ready
        if (Lobby.Team() == 1) { teamA.Label = "> Team A <"; teamB.Label = "Team B"; }
        else { teamA.Label = "Team A"; teamB.Label = "> Team B <"; }
        if (Lobby.Ready()) { readyBtn.Label = "READY!"; } else { readyBtn.Label = "READY"; }
        leaveBtn.Visible = size > 1;
        startBtn.Label = StartHint();
        if (CanStart()) { startBtn.SetStyle("lobby_start.xml"); } else { startBtn.SetStyle("lobby_start_off.xml"); }
        if (Lobby.Ready()) { readyBtn.SetStyle("lobby_ready_on.xml"); } else { readyBtn.SetStyle("lobby_ready.xml"); }
        if (Lobby.Team() == 1) { teamA.SetStyle("lobby_team_on.xml"); teamB.SetStyle("lobby_team.xml"); }
        else { teamA.SetStyle("lobby_team.xml"); teamB.SetStyle("lobby_team_on.xml"); }
        if (navTeam != null) { navTeam.SetStyle(teamShown ? "lobby_nav_active.xml" : "lobby_nav.xml"); }
        if (navFriends != null) { navFriends.SetStyle(friendsShown ? "lobby_nav_active.xml" : "lobby_nav.xml"); }
        if (coinsText != null) {
            int wallet = Inventory.Coins;
            if (wallet <= 0) { wallet = Inventory.StartCoins; }        // the match budget until a match has been played
            coinsText.Text = "COINS " + wallet;
        }

        // party slots
        for (int i = 0; i < MaxParty; i++) {
            if (i < size) {
                string tag = "";
                if (Lobby.SlotLeader(i)) { tag = "LEADER  "; }
                slotName[i].Text = Lobby.SlotName(i);
                slotInfo[i].Text = "LV " + Lobby.SlotLevel(i) + "   Team " + TeamLetter(Lobby.SlotTeam(i));
                if (Lobby.SlotReady(i) || Lobby.SlotLeader(i)) { slotState[i].Text = tag + "READY"; }
                else { slotState[i].Text = "NOT READY"; }
                kick[i].Visible = leader && !Lobby.SlotLocal(i);
            } else {
                slotName[i].Text = "Empty";
                slotInfo[i].Text = "Invite a friend";
                slotState[i].Text = "";
                kick[i].Visible = false;
            }
        }

        // incoming invites (rows are hidden when unused)
        int inv = Lobby.InviteCount();
        invitesHeader.Visible = inv > 0;
        for (int i = 0; i < MaxInvites; i++) {
            inviteRow[i].Visible = i < inv;
            if (i < inv) { inviteText[i].Text = Lobby.InviteFrom(i) + " invited you"; }
        }

        // friends
        int fc = Lobby.FriendCount();
        for (int i = 0; i < MaxFriends; i++) {
            friendRow[i].Visible = i < fc;
            if (i < fc) {
                friendName[i].Text = Lobby.FriendName(i) + "  LV " + Lobby.FriendLevel(i);
                FriendState st = Lobby.FriendStatus(i);
                if (st == FriendState.Online) { friendStatus[i].Text = "Online"; }
                else if (st == FriendState.InMatch) { friendStatus[i].Text = "In match"; }
                else { friendStatus[i].Text = "Offline"; }
                if (Lobby.FriendInvited(i)) { friendInvite[i].Label = "Sent"; } else { friendInvite[i].Label = "Invite"; }
                friendInvite[i].Visible = st == FriendState.Online && leader;
            }
        }
    }

    private string TeamLetter(int team) {
        if (team == 1) { return "A"; }
        return "B";
    }
}
