package AlphaGame;

import AlphaEngine;

// =============================================================================
// Spinner.gs — general-purpose spinner. Replaces the hard-coded native crate spin.
// Tune per node with <Param> elements of its scene <Script> (all optional; the script's own value is the default):
//   "Tree": { "Scripts": ["Spinner.gs"],
//             "Params":  { "degreesPerSecond": 45, "axis": [0,1,0], "pingPong": false } }
// or globally through the engine data path named in [Export("...")] below.
// Update (not FixedUpdate) so it is smooth at the render rate; the engine publishes the
// new rotation to the renderer after every script callback.
// =============================================================================
public class Spinner : NodeScript {
    [Export("vars.spinnerDegreesPerSecond")] float degreesPerSecond = 90.0;
    [Export] Vector3 axis = Vector3{0.0, 1.0, 0.0};
    [Export] bool pingPong = false;
    private float t = 0.0;

    public void Start() {
        Debug.Log($"Spinner on {Name}");
    }

    public void Update(float dt) {
        float step = degreesPerSecond * dt;
        if (pingPong) {
            // sweep back and forth: flip direction every 2 seconds
            t += dt;
            if (t > 4.0) { t -= 4.0; }
            if (t > 2.0) { step = -step; }
        }
        Vector3 r = transform.Rotation;
        transform.Rotation = Vector3{r.X + axis.X * step, r.Y + axis.Y * step, r.Z + axis.Z * step};
    }
}
