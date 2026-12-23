package AlphaGame;

import AlphaEngine;

// =============================================================================
// ArmorSet - what ONE character wears: a Vest and a Helmet (assets/Armors/<Name>.toml, ArmorData). Plain data + rules, no node: PlayerMover.gs and
// Enemy.gs each hold one for their character and send every bullet / melee hit through Absorb() before the health is touched:
//     int through = armor.Absorb(damage, head);       // a body hit meets the vest, a headshot meets the helmet (what each covers is its data)
// Every piece takes Absorb x damage of the hit and loses DurabilityLoss x that from its durability; at 0 it is broken and takes nothing more.
// A piece that gives out in the middle of a hit takes only what durability it had left.
// =============================================================================
public class ArmorSet {
    private string vestName = "";
    private string helmetName = "";
    private float vestDur = 0.0;
    private float vestMax = 0.0;
    private float helmetDur = 0.0;
    private float helmetMax = 0.0;

    // the set a character starts with: its character's pieces (CharacterData), a participant may replace them ("" = keep, "None" = none)
    public static ArmorSet For(CharacterData character, ParticipantData participant) {
        ArmorSet worn = new ArmorSet();
        string vest = "";
        string helmet = "";
        if (character != null) { vest = character.Vest; helmet = character.Helmet; }
        if (participant != null) {
            if (participant.Vest != "") { vest = participant.Vest; }
            if (participant.Helmet != "") { helmet = participant.Helmet; }
        }
        worn.Wear(vest);
        worn.Wear(helmet);
        return worn;
    }

    // put a piece on, at full durability: it goes to its own slot, replacing what was there ("" / "None" = nothing)
    public void Wear(string name) {
        if (name == "" || name == "None") { return; }
        ArmorData d = Assets.LoadDataObject<ArmorData>(name);
        if (d == null) {
            Debug.Warn("ArmorSet: no ArmorData '" + name + "' (assets/Armors/)");
            return;
        }
        if (d.Slot == "Helmet") {
            helmetName = name;
            helmetMax = Math.Max(d.Durability, 0.0);
            helmetDur = helmetMax;
        } else {
            vestName = name;
            vestMax = Math.Max(d.Durability, 0.0);
            vestDur = vestMax;
        }
    }

    // take a slot's piece off
    public void Remove(string slot) {
        if (slot == "Helmet") { helmetName = ""; helmetMax = 0.0; helmetDur = 0.0; }
        else { vestName = ""; vestMax = 0.0; vestDur = 0.0; }
    }

    public string VestName() { return vestName; }
    public string HelmetName() { return helmetName; }
    // 0..1: how much of the piece is left (0 = none worn, or broken)
    public float VestFraction() {
        if (vestMax <= 0.0) { return 0.0; }
        return Math.Clamp(vestDur / vestMax, 0.0, 1.0);
    }
    public float HelmetFraction() {
        if (helmetMax <= 0.0) { return 0.0; }
        return Math.Clamp(helmetDur / helmetMax, 0.0, 1.0);
    }

    // how much of `damage` one piece takes (it wears accordingly); 0 when it is not worn, broken, or does not cover this kind of hit
    private float TakenBy(bool vest, float damage, bool head) {
        string name = helmetName;
        float dur = helmetDur;
        if (vest) { name = vestName; dur = vestDur; }
        if (name == "" || dur <= 0.0) { return 0.0; }
        ArmorData d = Assets.LoadDataObject<ArmorData>(name);
        if (d == null) { return 0.0; }
        if (head && !d.CoversHead) { return 0.0; }
        if (!head && !d.CoversBody) { return 0.0; }
        float taken = damage * Math.Clamp(d.Absorb, 0.0, 1.0);
        float cost = taken * Math.Max(d.DurabilityLoss, 0.0);
        if (cost > dur) {                                       // it gives out mid-hit: it takes only what it had left
            taken = taken * dur / cost;
            cost = dur;
        }
        dur -= cost;
        if (vest) { vestDur = dur; } else { helmetDur = dur; }
        return taken;
    }

    // the damage that reaches the health: a hit goes through the vest, then the helmet (each covers body and / or head hits, as its data says)
    public int Absorb(int damage, bool head) {
        if (damage <= 0) { return 0; }
        float left = damage;
        left -= TakenBy(true, left, head);
        left -= TakenBy(false, left, head);
        int through = (int)(left + 0.5);
        if (through < 1) { through = 1; }                        // a hit that was not fully stopped still hurts a little
        return through;
    }
}
