package AlphaGame;

import AlphaEngine;

// =============================================================================
// Inventory.gs - what the player carries: TWO weapon slots and ONE throwable, plus the coins the Store takes. A HELPER script (plain class,
// never attached; the state is static, one copy for the whole game). Backpack.gs draws it and handles the taps; PlayerMover.gs throws.
//
//   Inventory.NewMatch(weapon);                  // a match starts: the default loadout, 1500 coins
//   Inventory.Select(weapon, slot);              // take the weapon of slot 0 / 1 in hand
//   string msg = Inventory.Buy(weapon, "Rifle"); // the Store: a new weapon (into a free slot, else instead of the one in hand) or more ammo
//   Inventory.AddCoins(75);                      // a kill (Enemy.gs)
// Ammo itself (the magazine, the spare rounds, the reload) belongs to Weapon.gs, per weapon.
// =============================================================================
public class Inventory {
    public static string[] Weapons = new string[2];    // slot 0 / 1: the weapon's name ("" = empty)
    public static int Selected = 0;                    // the weapon slot in hand
    public static string Throwable = "Molotov";
    public static string ThrowableIcon = "molotov_bottle.png";   // the throwable slot's picture
    public static int Throwables = 0;                  // the throwable slot holds ONE
    public static int Coins = 0;

    public static int StartCoins = 1500;
    public static int ThrowablePrice = 150;
    public static int KillReward = 75;
    public static bool ThrowQueued = false;            // the throwable slot was tapped: PlayerMover.gs throws it

    // a new match: the first two weapons of Weapons/*.toml (Rifle and Pistol when they exist), one throwable and the starting coins
    public static void NewMatch(Weapon w) {
        Weapons[0] = "";
        Weapons[1] = "";
        if (w == null) { return; }
        int n = w.Count();
        int rifle = w.IndexOf("Rifle");
        int pistol = w.IndexOf("Pistol");
        if (rifle < 0) { rifle = 0; }
        if (pistol < 0 || pistol == rifle) { if (rifle == 0) { pistol = 1; } else { pistol = 0; } }
        if (rifle < n) { Weapons[0] = w.Name(rifle); }
        if (pistol < n) { Weapons[1] = w.Name(pistol); }
        Throwables = 1;
        Coins = StartCoins;
        ThrowQueued = false;
        Selected = 0;
        Select(w, 0);
    }

    public static bool Owns(string name) { return Weapons[0] == name || Weapons[1] == name; }

    public static void Select(Weapon w, int slot) {
        if (w == null || slot < 0 || slot > 1) { return; }
        if (Weapons[slot] == "") { return; }
        Selected = slot;
        w.Equip(w.IndexOf(Weapons[slot]));
    }

    // Drop the weapon of a slot (its ammo stays with its name: picking it up again, i.e. buying it back, finds it)
    public static void DropWeapon(Weapon w, int slot) {
        if (slot < 0 || slot > 1 || Weapons[slot] == "") { return; }
        Weapons[slot] = "";
        if (Selected == slot) {
            int other = 1 - slot;
            if (Weapons[other] != "") { Select(w, other); }
            else if (w != null) { w.Holster(); }
        }
    }

    public static void DropThrowable() { Throwables = 0; }

    public static void AddCoins(int n) { Coins += n; }

    // true when the player was able to pay: the throwable only fits when the slot is empty
    public static string BuyThrowable() {
        if (Throwables >= 1) { return "Your throwable slot is full"; }
        if (Coins < ThrowablePrice) { return "Not enough coins"; }
        Coins -= ThrowablePrice;
        Throwables = 1;
        return "Bought " + Throwable;
    }

    // The Store: a weapon not carried goes into a free slot (else it replaces the one in hand) and is taken in hand; a weapon already carried
    // gets its starting spare rounds for a quarter of its price. Returns what to tell the player.
    public static string Buy(Weapon w, string name) {
        if (w == null) { return ""; }
        WeaponData d = Assets.LoadDataObject<WeaponData>(name);
        if (d == null) { return "Unknown weapon"; }
        if (Owns(name)) {
            int ammoPrice = Math.Max(d.Price / 4, 1);
            if (Coins < ammoPrice) { return "Not enough coins"; }
            Coins -= ammoPrice;
            w.GiveAmmo(name, d.ReserveAmmo);
            return name + ": +" + (int)d.ReserveAmmo + " rounds";
        }
        if (Coins < d.Price) { return "Not enough coins"; }
        int slot = -1;
        if (Weapons[0] == "") { slot = 0; }
        else if (Weapons[1] == "") { slot = 1; }
        else { slot = Selected; }                      // both slots full: the weapon in hand is replaced
        Coins -= d.Price;
        Weapons[slot] = name;
        Select(w, slot);
        return "Bought " + name;
    }
}
