package AlphaEngine;
// Component: what a script is attached to. `Self` is private (injected by the engine); scripts use nodeObject / Node / transform.
//   nodeObject  the object the script sits on: a Node3D (3D world) or a view (UI). Name, Active, TypeName, AttachComponent<T>() live there.
//   Node        the same object as a Node3D, or null when the script sits on a view
//   transform   the Node3D's Transform, or null on a view
public class Component {
    NodeObject Self;
    Transform _transform;
    Node3D _node;
    bool _nodeKnown = false;

    public NodeObject nodeObject { get { return Self; } }

    public Node3D Node {
        get {
            if (!_nodeKnown) {
                _nodeKnown = true;
                if (Self instanceof Node3D) { _node = cast<Node3D>(Self); }   // a native reference carries its real type: "Mesh3D" is a Node3D, "Button" is not
            }
            return _node;
        }
    }

    // Position / Rotation / Scale / Translate / Rotate / LookAt / Forward() live ONLY on `transform`:
    //   transform.Position = v;   transform.Position.Y;   transform.Translate(d);   transform.LookAt(t)
    public Transform transform { get { if (_transform == null) { Node3D n = Node; if (n != null) { _transform = n.Transform; } } return _transform; } }

    public bool Active { get { return Self.Active; } set { Self.Active = value; } }
    public void SetActive(bool active) { Self.Active = active; }
    public bool IsActive() { return Self.Active; }
    public Transform GetTransform() { return transform; }
}

// NodeScript: the base class of every script.
//
// There are NO lifecycle methods here on purpose. A script just declares the ones it wants and the engine calls
// exactly those (it looks them up once, when the script is created):
//     void Awake() {}            void Start() {}             void Update(float dt) {}
//     void FixedUpdate(float dt) {}   void LateUpdate(float dt) {}   void OnDestroy() {}
//     void OnMove() {}                                      fixed step, before FixedUpdate: call MoveAndSlide here
//     void OnCollisionEnter(CollisionInfo collision) {}     OnCollisionStay / OnCollisionExit
//     void OnTriggerEnter(CollisionInfo other) {}           OnTriggerStay / OnTriggerExit
// A method a script does not declare costs nothing: there is no empty base method to resolve and call.
public class NodeScript : Component {
    public string Name { get { return Self.Name; } }
    public int    Id   { get { Node3D n = Node; if (n == null) { return -1; } return n.Id; } }

    // Components. `[TypeArgs]` makes the compiler pass the type argument as a trailing String:
    //    Character3D c = GetComponent<Character3D>();   ==   GetComponent("Character3D")
    //    Enemy[] all  = GetComponents<Enemy>();
    // The calling script's node is searched first, then the scene. Script classes (derived ones count) and the native
    // classes (Node3D, Mesh3D, Collision3D, StaticBody3D, Character3D, Camera3D, Light3D) resolve.
    // Work for a script on a node AND on a view (on a view: script classes and Camera3D only, there is no 3D node to search from).
    [TypeArgs] public T GetComponent<T>(String type) { return Self.GetComponent(type); }
    [TypeArgs] public T[] GetComponents<T>(String type) { return Self.GetComponents(type); }
    // Adds a script class to THIS object at runtime (a node or a view):  Health h = AttachComponent<Health>();
    // (On another object: other.AttachComponent<Health>(), on a Node3D or on a view. Each script gets a component of its own.)
    [TypeArgs] public T AttachComponent<T>(String type) { return Self.AttachComponent(type); }

    // UI. Button b = GetComponent<Button>("btn-id");   TextView t = GetComponent<TextView>("txt-id");
    // Looks the id up in every screen; null (and a logcat warning) if the id is unknown or the view is not a T.
    // Events are polled: b.ConsumeClick(), sw.ConsumeChanged(). See Runtime/UIBindings.cpp.
    [TypeArgs] public T GetComponent<T>(String id, String type) { return UI.Find(id, type); }

    // Instantiate(source): copy of a node (mesh, collider, stats, scripts) at its own place.
    // InstantiateAt(source, position, rotation): copy placed at position / Euler degrees.
    public Node3D Instantiate(Node3D source) { return Scene.Instantiate(source); }
    public Node3D InstantiateAt(Node3D source, Vector3 position, Vector3 rotation) { return Scene.InstantiateAt(source, position, rotation); }

    public Node3D GetNode() { return Node; }
}
