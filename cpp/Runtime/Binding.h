#pragma once
// Runtime/Binding.h - registers the native classes GScript can see. One Bind_<Type>() per native type, defined in
// Binding.cpp; the functions they bind live in <Type>Bindings.h/.cpp; the script-side declaration of each class is
// assets/api/<Type>.gs (listed in assets/api/index.txt). To expose a new native type: add its struct, its
// <Type>Bindings.{h,cpp}, a Bind_<Type>() here, and a <Type>.gs + one line in index.txt.
void Bind_Vector3();
void Bind_Transform();
void Bind_NodeObject();
void Bind_Node3D();
void Bind_Mesh3D();
void Bind_Collision3D();
void Bind_StaticBody3D();
void Bind_Cube3D();
void Bind_Capsule3D();
void Bind_Character3D();
void Bind_Camera3D();
void Bind_Light3D();
void Bind_Line3D();
void BindNativeClasses();   // all of the above, once (idempotent)
