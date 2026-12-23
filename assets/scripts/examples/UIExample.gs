package AlphaGame;

import AlphaEngine;

// =============================================================================
// UIExample.gs — how a script binds UI views (copy this pattern).
//
//   GetComponent<T>("id")   T = Button, TextView, EditText, Switch, Checkbox, Slider, ProgressBar,
//                    ImageView, ScrollView, Layout, View. Returns null (+ a logcat warning)
//                    when the id is unknown or the view is not a T.
//   Events are polled once per frame:  btn.ConsumeClick()   sw.ConsumeChanged()
// Not attached by default; move it out of examples/ and add a <Script> for it to a scene node to try it.
// =============================================================================
public class UIExample : NodeScript {
    private Button srtbtn;
    private TextView lvtxt;

    public void Awake() {
        srtbtn = GetComponent<Button>("lobby-start");
        lvtxt = GetComponent<TextView>("lobby-level");
    }

    public void Update(float dt) {
        if (srtbtn != null && srtbtn.ConsumeClick()) {
            lvtxt.Text = "start pressed";
        }
    }
}
