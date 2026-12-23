# GScript style used by the shipped scripts (assets/scripts)

- `package AlphaGame;` + `import AlphaEngine;` first; one class per file, class name = file name. Types only (enums) are allowed without a class.
- Defaults on the field declaration (`float velX = 0.0;`), not in `Awake()`. Tunables are `[Export]` (optionally `[Export("config.path")]`).
- Components through typed fields: `private Camera3D camera;` ... `camera = GetComponent<Camera3D>();`, UI through `GetComponent<Button>("id")`.
  No `this.`, no `AsX()`, no native global singletons for things a component owns.
- Position / rotation / scale only through `transform` (`transform.Position`, `transform.Rotation`). A `Position` getter returns a COPY: assign it back.
- Views are used through properties: `btn.On = true; img.Visible = false; txt.Text = "..."`. (`Switch.SetOn` / `IsOn` are the silent, switch-own forms.)
- Operators: `x += e`, `x -= e`, `i++` / `i--`; strings with interpolation `$"Killed {n} enemies"`.
  (`x += e` is used only when `e` has no top-level `+` / `-`, so it means exactly what `x = x + e` meant. Struct array elements keep the long form:
  `party[i].Timer = party[i].Timer - dt;`.)
- State is an `enum` (`GameState`, `AnimState`, `EnemyState`); shared flags live in `Session`; helper classes (`Roles`, `AnimStates`, `Lobby`) are plain classes, never attached.
- A script declares only the lifecycle methods it needs (`Awake`, `Start`, `Update(float dt)`, `FixedUpdate`, `LateUpdate`, `OnDestroy`, `OnMove`, `OnCollision*`, `OnTrigger*`).
- One script = one ScriptComponent; an object has as many as it has scripts. Add one at runtime with `AttachComponent<T>()` (see examples/AttachExample.gs).
- Collections: `import lang;` and `List<T>`, iterated with `for (Node3D e in Roles.Enemies()) { ... }` (see Roles.gs).
- A script on a VIEW (`<Button ...><Script alpha:src="..."/></Button>`, see examples/PulseButton.gs): `nodeObject` is the object, `Node` is null (no 3D node), `transform` is null; `GetComponent<T>()` finds script classes (and Camera3D) from a view too.
- Available but not used by the shipped scripts yet: ternary `a ? b : c`, `??`, lambdas `=>`, `var`, `async` / `await` and coroutines (`import threading;`).
- Check scripts on a PC with `tools/gscheck/check_scripts.sh` (semantic analysis + bytecode generation, no device).

## Combat and other "events": methods in the file that owns them
There is no global event hub and no delegate: the code of a thing lives in that thing's script, and other scripts call it directly.
- A script exposes the few public methods others may call (`TakeDamage(attacker, damage)`, `Heal(amount)`); inside, it calls ITS OWN named
  handlers: `OnPlayerHit`, `OnPlayerDeath`, `OnPlayerSpawned` (PlayerMover.gs), `OnEnemyHit`, `OnEnemyDeath`, `OnEnemySpawned` (Enemy.gs),
  `OnBulletHit` (Bullet.gs). What reacts to a hit (the HP bar, the hurt voice, the camera shake, the kill count) is written in those handlers.
- Whoever detects the fact calls the owner: Bullet.gs finds `Enemy` / `PlayerMover` on what it hit and calls `TakeDamage`; Enemy.gs does the same
  to its target.
- Widgets are looked up (`GetComponent<T>`) by the script that drives them; continuous input (sticks, buttons) is read where it is used.
