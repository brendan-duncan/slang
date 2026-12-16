//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage fragment -entry main -propagate-constant-args
//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage fragment -entry main -inline-threshold 16
//TEST:SIMPLE(filecheck=INLINE): -target wgsl -stage fragment -entry main -inline-threshold 16

// WGSL rejects a shader when a builtin's constant arguments fall outside its domain: clamp with
// low above high, acos(2), smoothstep with equal edges. It checks as soon as the arguments the
// rule reads are constants, even when another argument is a runtime value. HLSL evaluates these
// calls at runtime, so constant-argument propagation and inlining must not leave such a call with
// its offending arguments constant.

float shade(float x, float lo, float hi) { return clamp(x, lo, hi); }
float angle(float x) { return acos(x); }
float edge(float a, float b, float x) { return smoothstep(a, b, x); }

// CHECK-NOT: clamp({{[^,]*}}, 0.2{{[0-9]+}}f, 0.1{{[0-9]+}}f)
// CHECK-NOT: acos(2.0f)
// CHECK-NOT: smoothstep(0.0f, 0.0f,
// CHECK: @fragment
// CHECK-NOT: clamp({{[^,]*}}, 0.2{{[0-9]+}}f, 0.1{{[0-9]+}}f)
// CHECK-NOT: acos(2.0f)
// CHECK-NOT: smoothstep(0.0f, 0.0f,

// Once inlined, a valid constant range stays constant.
// INLINE: clamp({{[^,]*}}, 0.0f, 1.0f)

[shader("fragment")]
float4 main(float t : TEXCOORD0) : SV_Target
{
    float allConstant = shade(0.24, 0.24, 0.18) + angle(2.0) + edge(0.0, 0.0, 0.5);
    float runtimeValue = shade(t, 0.24, 0.18) + edge(0.0, 0.0, t);
    return float4(allConstant, runtimeValue, shade(t, 0.0, 1.0), 1.0);
}
