package AlphaGame;

import AlphaEngine;

// =============================================================================
// AttachExample.gs - AttachComponent<T>(): add scripts to an object at runtime.
//
//   * Every script lives in a ScriptComponent of its own; a node (or a view) can have as many as it has scripts.
//   * AttachComponent<T>() creates a new instance of the script class T and returns it (null if T is not a loaded script class).
//   * It works on this node, on another node, and on a view:   other.AttachComponent<Health>();   button.AttachComponent("Spinner");
//   * Awake / Start run for the new script on the spot when the node is already running, else with the next lifecycle pass.
// Not attached by default; move it out of examples/ and add a <Script> for it to a scene node to try it.
// =============================================================================
public class AttachExample : NodeScript {
    [Export] float spinSpeed = 90.0;

    private Spinner spinner;

    public void Start() {
        spinner = AttachComponent<Spinner>();          // a second script on THIS node, in its own component
        if (spinner == null) { return; }

        Node3D other = Scene.Find("Crate");
        if (other != null) {
            Bobber bob = other.AttachComponent<Bobber>();    // and one on another node
        }
    }
}
