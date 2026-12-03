// bool / boolN members in a cbuffer or structured buffer are stored as u32 and converted on
// access (WGSL bool is not host-shareable).
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=SB): -target wgsl -stage compute -entry sbMain


// Layout of the cbuffer bool members: bool4 -> vec4<u32>, bool -> u32 with @align(16) after it.

cbuffer Meta : register(b0)
{
    bool4 metaControl;
    bool  flag;
    float4 color;
    bool2x2 bm;
    bool arr[3];
};

// WGSL: metaControl_{{[0-9]+}} : vec4<u32>
// WGSL: flag_{{[0-9]+}} : u32
// WGSL: color_{{[0-9]+}} : vec4<f32>
// WGSL: bool(Meta_{{[0-9]+}}.flag_{{[0-9]+}})
float4 main() : SV_Target
{
    float4 c = color;
    if (metaControl.x) c.x = 1;
    if (flag) c.y = 1;
    if (bm[1][0]) c.z = 1;
    if (arr[2]) c.w = 1;
    return c;
}

struct S { bool b; bool3 b3; float f; };
RWStructuredBuffer<S> sb;
RWStructuredBuffer<bool> bb;

// SB: struct S_std430_{{[0-9]+}}
// SB: b_{{[0-9]+}} : u32,
// SB: b3_{{[0-9]+}} : vec3<u32>,
// SB: array<u32>
[numthreads(1, 1, 1)]
void sbMain(uint tid : SV_DispatchThreadID)
{
    S s = sb[tid];
    s.b = !s.b;
    s.b3.y = !s.b3.y;
    sb[tid] = s;
    bb[tid] = sb[tid].b && bb[tid + 1];
}
