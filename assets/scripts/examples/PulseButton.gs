package AlphaGame;

import AlphaEngine;

// =============================================================================
// PulseButton.gs - a script that sits ON a view (not on a 3D node).
//
//   <Button alpha:id="@+id/fire" alpha:text="Fire" alpha:onClick="OnFire">
//       <Script alpha:src="res://scripts/PulseButton.gsrc"/>
//   </Button>
//
//   * `nodeObject` is the view itself; `Node` and `transform` are null (a view has no 3D node).
//   * onClick="OnFire" calls OnFire() HERE first (the view's own scripts), then on the canvas node's scripts if nobody here has it.
//   * Works in a screen canvas and in a world-space canvas (views nested in a 3D node).
//   * Not attached by default; move it out of examples/ to use it.
// =============================================================================
public class PulseButton : NodeScript {
    [Export] float speed = 3.0;

    private Button button;
    private float t = 0.0;
    private int shots = 0;

    public void Awake() {
        button = cast<Button>(nodeObject);
    }

    public void Update(float dt) {
        if (button == null) { return; }
        t += dt * speed;
        button.On = Math.Sin(t) > 0.0;          // blink the toggle state
    }

    private void OnFire() {
        shots++;
        if (button != null) { button.Label = $"Fire {shots}"; }
    }
}
