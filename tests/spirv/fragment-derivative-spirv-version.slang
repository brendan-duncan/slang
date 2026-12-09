//TEST:SIMPLE(filecheck=CHECK): -target spirv -profile spirv_1_3 -entry fragMain -stage fragment

// Derivatives are also available in ray tracing and mesh stages, which need SPIR-V 1.4. A fragment
// shader that uses them only needs its own stage's requirements, so it stays at the requested 1.3.

// CHECK: ; Version: 1.3

float4 fragMain(float4 p : SV_Position) : SV_Target
{
    return ddx(p) + ddy(p) + fwidth(p);
}
