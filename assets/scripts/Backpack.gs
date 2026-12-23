package AlphaGame;

import AlphaEngine;

// =============================================================================
// Backpack.gs - the inventory HUD (a host script on the HUD <Canvas>; the widgets are XML: ui/match.xml).
//   * the slot bar at the bottom: weapon 1, weapon 2, the throwable. A tap takes a weapon in hand; the throwable slot throws it.
//     The slot in hand is lit; each shows the item and its ammo (magazine / spare rounds)
//   * the ammo line and the Reload button by the fire stick (a reload also starts by itself when the magazine runs dry)
//   * Backpack: the three slots, with a Drop button each;   Store: weapons and the Molotov for coins (a kill pays Inventory.KillReward)
// The state is Inventory.gs, the ammo is Weapon.gs.
// =============================================================================
public class Backpack : NodeScript {
    private Weapon weapon;
    private Button[] slot = new Button[3];
    private Button reloadBtn;
    private Button bagBtn;
    private Button storeBtn;
    private Button[] slotBg = new Button[3];          // the slot's flat panel (its style shows which one is in hand)
    private ImageView[] slotIcon = new ImageView[3];  // the weapon silhouette
    private TextView[] slotName = new TextView[3];    // shown instead of the picture when the item has none
    private TextView[] slotAmmo = new TextView[3];    // "magazine/reserve" at the slot's bottom-left
    private string[] iconShown = new string[3];       // the picture each slot loaded last (a picture is only swapped when it changes)
    private TextView coinsText;
    private Layout bagPanel;
    private Layout storePanel;
    private Button[] bagRow = new Button[3];
    private Button[] bagDrop = new Button[3];
    private Button bagClose;
    private Button[] storeRow = new Button[5];
    private Button storeMolotov;
    private Button storeClose;

    private bool started = false;
    private float refreshTimer = 0.0;
    private int storeCount = 0;          // weapons listed in the Store (at most 5)

    public void Awake() {
        for (int i = 0; i < 3; i++) {
            slot[i] = GetComponent<Button>($"weaponSlot{i}");
            slotBg[i] = GetComponent<Button>($"slotBg{i}");
            slotIcon[i] = GetComponent<ImageView>($"slotIcon{i}");
            slotName[i] = GetComponent<TextView>($"slotName{i}");
            slotAmmo[i] = GetComponent<TextView>($"slotAmmo{i}");
            iconShown[i] = "";
            bagRow[i] = null;
        }
        bagRow[0] = GetComponent<Button>("bag-w0");
        bagRow[1] = GetComponent<Button>("bag-w1");
        bagRow[2] = GetComponent<Button>("bag-t");
        bagDrop[0] = GetComponent<Button>("bag-drop-w0");
        bagDrop[1] = GetComponent<Button>("bag-drop-w1");
        bagDrop[2] = GetComponent<Button>("bag-drop-t");
        for (int i = 0; i < 5; i++) { storeRow[i] = GetComponent<Button>($"store-{i}"); }
        storeMolotov = GetComponent<Button>("store-molotov");
        storeClose = GetComponent<Button>("store-close");
        bagClose = GetComponent<Button>("bag-close");
        reloadBtn = GetComponent<Button>("btn-reload");
        bagBtn = GetComponent<Button>("btn-bag");
        storeBtn = GetComponent<Button>("btn-store");
        coinsText = GetComponent<TextView>("tv-coins");
        bagPanel = GetComponent<Layout>("bag-panel");
        storePanel = GetComponent<Layout>("store-panel");
    }

    // the player (and its weapon node) can be created after this script starts
    private void FindWeapon() {
        if (weapon != null) { return; }
        Node3D w = Scene.Find("PlayerWeapon");
        if (w != null) { weapon = w.GetComponent<Weapon>(); }
    }

    public void Update(float dt) {
        FindWeapon();
        if (weapon == null || weapon.Count() <= 0) { return; }
        if (!started) {
            started = true;
            Inventory.NewMatch(weapon);
            storeCount = Math.Min(weapon.Count(), 5);
        }
        PollTaps();
        refreshTimer -= dt;
        if (refreshTimer <= 0.0) {
            refreshTimer = 0.08;
            Refresh();
        }
    }

    private bool PanelOpen() {
        bool bag = bagPanel != null && bagPanel.Visible;
        bool store = storePanel != null && storePanel.Visible;
        return bag || store;
    }

    private void OpenBag(bool open) {
        if (bagPanel != null) { bagPanel.Visible = open; }
        if (open && storePanel != null) { storePanel.Visible = false; }
    }

    private void OpenStore(bool open) {
        if (storePanel != null) { storePanel.Visible = open; }
        if (open && bagPanel != null) { bagPanel.Visible = false; }
    }

    private void PollTaps() {
        // the slot bar
        for (int i = 0; i < 2; i++) {
            if (slot[i] != null && slot[i].ConsumeClick()) { Inventory.Select(weapon, i); }
        }
        if (slot[2] != null && slot[2].ConsumeClick()) {
            if (Inventory.Throwables > 0 && !PanelOpen()) { Inventory.ThrowQueued = true; }
        }
        if (reloadBtn != null && reloadBtn.ConsumeClick()) {
            if (!weapon.Reload() && !weapon.Reloading()) {
                if (weapon.AmmoReserve() <= 0) { UI.Toast("No spare ammo"); }
            }
        }
        if (bagBtn != null && bagBtn.ConsumeClick()) { OpenBag(!(bagPanel != null && bagPanel.Visible)); }
        if (storeBtn != null && storeBtn.ConsumeClick()) { OpenStore(!(storePanel != null && storePanel.Visible)); }
        if (bagClose != null && bagClose.ConsumeClick()) { OpenBag(false); }
        if (storeClose != null && storeClose.ConsumeClick()) { OpenStore(false); }

        // the Backpack: a row takes the weapon in hand, Drop empties the slot
        for (int i = 0; i < 2; i++) {
            if (bagRow[i] != null && bagRow[i].ConsumeClick()) { Inventory.Select(weapon, i); }
            if (bagDrop[i] != null && bagDrop[i].ConsumeClick()) { Inventory.DropWeapon(weapon, i); }
        }
        if (bagRow[2] != null) { bagRow[2].ConsumeClick(); }
        if (bagDrop[2] != null && bagDrop[2].ConsumeClick()) { Inventory.DropThrowable(); }

        // the Store
        for (int i = 0; i < storeCount; i++) {
            if (storeRow[i] != null && storeRow[i].ConsumeClick()) {
                string msg = Inventory.Buy(weapon, weapon.Name(i));
                if (msg != "") { UI.Toast(msg); }
            }
        }
        if (storeMolotov != null && storeMolotov.ConsumeClick()) { UI.Toast(Inventory.BuyThrowable()); }
    }

    // a whole number as text ("30", never "30.000000": a number that went through a dictionary or a toml prints as a float unless it is cast)
    private string Num(int v) { return "" + v; }

    // "Rifle  24/90" for a weapon slot (the one in hand lit); "[ empty ]" for an empty one
    private string WeaponText(int s) {
        string name = Inventory.Weapons[s];
        if (name == "") { return Num(s + 1) + "  [ empty ]"; }
        if (s == Inventory.Selected && weapon.Armed()) {
            if (weapon.Reloading()) { return Num(s + 1) + "  " + name + "  reloading"; }
            return Num(s + 1) + "  " + name + "  " + Num(weapon.AmmoMag()) + "/" + Num(weapon.AmmoReserve());
        }
        return Num(s + 1) + "  " + name;
    }

    // One slot: the panel style, the picture (or the name when the item has none) and the ammo text
    private void ShowSlot(int s, string itemName, string icon, string ammo, bool inHand) {
        if (slotBg[s] != null) { string style = s == 2 ? "hud_slot_round" : "hud_slot";      // the throwable slot is a circle
            slotBg[s].SetStyle(inHand ? style + "_active.xml" : style + ".xml"); }
        bool hasIcon = icon != "";
        if (slotIcon[s] != null) {
            slotIcon[s].Visible = hasIcon;
            if (hasIcon && iconShown[s] != icon) { iconShown[s] = icon; slotIcon[s].SetImage(icon); }
        }
        if (slotName[s] != null) { slotName[s].Text = hasIcon ? "" : itemName; }
        if (slotAmmo[s] != null) { slotAmmo[s].Text = ammo; }
    }

    private void Refresh() {
        for (int i = 0; i < 2; i++) {
            string name = Inventory.Weapons[i];
            bool inHand = i == Inventory.Selected && name != "";
            if (name == "") { ShowSlot(i, "Empty", "", "", false); }
            else {
                WeaponData d = Assets.LoadDataObject<WeaponData>(name);
                string icon = "";
                if (d != null) { icon = d.Icon; }
                ShowSlot(i, name, icon, Num(weapon.AmmoMagOf(name)) + "/" + Num(weapon.AmmoReserveOf(name)), inHand);
            }
            if (bagRow[i] != null) {
                bagRow[i].Label = WeaponText(i);
                if (inHand) { bagRow[i].SetStyle("hud_row_active.xml"); } else { bagRow[i].SetStyle("hud_row.xml"); }
            }
        }
        if (Inventory.Throwables > 0) { ShowSlot(2, Inventory.Throwable, Inventory.ThrowableIcon, "x" + Num(Inventory.Throwables), false); }
        else { ShowSlot(2, "Empty", "", "", false); }
        if (bagRow[2] != null) {
            if (Inventory.Throwables > 0) { bagRow[2].Label = "3  " + Inventory.Throwable + "  x" + Num(Inventory.Throwables); }
            else { bagRow[2].Label = "3  [ empty ]"; }
        }
        if (reloadBtn != null) { reloadBtn.SetAlpha(weapon.Reloading() ? 0.45 : 0.9); }     // dimmed while the reload runs
        if (coinsText != null) { coinsText.Text = "Coins  " + Num(Inventory.Coins); }

        if (storePanel != null && storePanel.Visible) { RefreshStore(); }
    }

    private void RefreshStore() {
        for (int i = 0; i < 5; i++) {
            if (storeRow[i] == null) { continue; }
            if (i >= storeCount) { storeRow[i].Visible = false; continue; }
            storeRow[i].Visible = true;
            string name = weapon.Name(i);
            WeaponData d = Assets.LoadDataObject<WeaponData>(name);
            if (d == null) { storeRow[i].Label = name; continue; }
            if (Inventory.Owns(name)) { storeRow[i].Label = name + "  owned  -  +" + Num(d.ReserveAmmo) + " rounds for " + Num(Math.Max(d.Price / 4, 1)); }
            else { storeRow[i].Label = name + "  -  " + Num(d.Price) + " coins   (" + Num(d.MagazineSize) + " per magazine)"; }
        }
        if (storeMolotov != null) {
            if (Inventory.Throwables > 0) { storeMolotov.Label = Inventory.Throwable + "  -  you carry one"; }
            else { storeMolotov.Label = Inventory.Throwable + "  -  " + Num(Inventory.ThrowablePrice) + " coins"; }
        }
    }
}
