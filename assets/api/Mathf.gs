package AlphaEngine;
// Mathf: the constants and small helpers that `Math` (Sin, Cos, Sqrt, Atan2 ...) does not have. Scripts used to declare their
// own `float PI = 3.14159265;`; use these instead.
//     float turns = angleRad / Mathf.TwoPi;       float deg = Mathf.NormalizeAngle(yaw - target);
public class Mathf {
    public static float PI = 3.14159265;
    public static float TwoPi = 6.2831853;
    public static float Deg2Rad = 0.01745329;     // degrees * Deg2Rad = radians
    public static float Rad2Deg = 57.29578;       // radians * Rad2Deg = degrees

    // an angle in degrees wrapped into -180 .. 180 (the shortest turn from 0)
    public static float NormalizeAngle(float degrees) {
        while (degrees > 180.0) { degrees = degrees - 360.0; }
        while (degrees < -180.0) { degrees = degrees + 360.0; }
        return degrees;
    }

    // an angle in radians wrapped into -PI .. PI
    public static float NormalizeRadians(float radians) {
        while (radians > PI) { radians = radians - TwoPi; }
        while (radians < -PI) { radians = radians + TwoPi; }
        return radians;
    }
}
