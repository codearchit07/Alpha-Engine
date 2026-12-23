package AlphaEngine;
// How AddForce / AddTorque apply what they are given.
//   Force           newtons, spread over the next fixed step (depends on mass)       a continuous push (thrusters, wind)
//   Acceleration    m/s^2 over the next fixed step (mass is ignored)                 a continuous push that ignores mass
//   Impulse         an instant change of momentum: velocity += value / mass          a hit, an explosion, a kick
//   VelocityChange  an instant change of velocity: velocity += value (mass ignored)  a launch pad
public enum ForceMode { Force, Acceleration, Impulse, VelocityChange }
