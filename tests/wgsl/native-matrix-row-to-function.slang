// A row of a native-stored cbuffer matrix passed to non-inlined functions (by value and by
// inout copy) keeps its users: the row is read through transpose() and passed on.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage vertex -entry main -matrix-layout-column-major
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry main -matrix-layout-column-major

// TINT: OpEntryPoint

[[vk::binding(1, 0)]] cbuffer Cam { float4x4 M; };

[noinline] float4 useRow(in float4 r) { return r * 2.0; }
[noinline] void modRow(inout float4 r) { r += 1.0; }

// WGSL: M_{{[0-9]+}} : mat4x4<f32>
// WGSL: useRow_{{[0-9]+}}(
// WGSL: modRow_{{[0-9]+}}(
// WGSL: transpose(
float4 main(float3 pos : POSITION) : SV_Position
{
    float4 a = useRow(M[2]);
    float4 c = M[1];
    modRow(c);
    return a + c;
}
