package AlphaGame;

import AlphaEngine;

// =============================================================================
// Bobber.gs — float a node up and down (pickups, signs, buoys).
//   "SomeNode": { "Scripts": ["Bobber.gs"], "Params": { "height": 0.4, "speed": 1.5, "phase": 0 } }
// =============================================================================
public class Bobber : NodeScript {
    [Export] float height = 0.25;
    [Export] float speed = 1.5;
    [Export] float phase = 0.0;
    private float baseY = 0.0;
    private float t = 0.0;

    public void Start() {
        baseY = transform.Position.Y;
        t = phase;
    }

    public void Update(float dt) {
        t += dt * speed;
        Vector3 p = transform.Position;
        transform.Position = Vector3{p.X, baseY + Math.Sin(t) * height, p.Z};
    }
}
