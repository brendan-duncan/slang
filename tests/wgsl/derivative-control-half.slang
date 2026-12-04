// WGSL's derivative built-ins (dpdx, dpdy, fwidth and their Fine and Coarse forms) take only f32 and
// vecN<f32>. A half argument is converted to f32, and the result back to f16. Every f16 value is
// exactly representable as an f32, so only the result is rounded.
//TEST:SIMPLE(filecheck=CHECK): -target wgsl -entry fragHalf -stage fragment

// A generic wrapper called with float compiles to the built-in directly.
//TEST:SIMPLE(filecheck=GEN): -target wgsl -entry fragGeneric -stage fragment

[shader("fragment")]
float4 fragHalf(float4 position : SV_Position) : SV_Target
{
    half h = half(position.x);
    half2 h2 = half2(position.xy);
    half a = ddx(h) + ddy_fine(h) + fwidth(h);
    half2 b = ddx_coarse(h2) + fwidth_coarse(h2) + fwidth_fine(h2);
    return float4(float(a), float2(b), 1);
}

// CHECK: enable f16;
// CHECK-DAG: dpdx({{\(*}}f32(
// CHECK-DAG: dpdyFine({{\(*}}f32(
// CHECK-DAG: fwidth({{\(*}}f32(
// CHECK-DAG: dpdxCoarse({{\(*}}vec2<f32>(
// CHECK-DAG: fwidthCoarse({{\(*}}vec2<f32>(
// CHECK-DAG: fwidthFine({{\(*}}vec2<f32>(

T fineX<T : __BuiltinFloatingPointType>(T v)
{
    return ddx_fine(v);
}

[shader("fragment")]
float4 fragGeneric(float4 position : SV_Position) : SV_Target
{
    return float4(fineX(position.x), 0, 0, 1);
}

// GEN: dpdxFine(
// GEN-NOT: f32(
