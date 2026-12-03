// A fixed-size varying array is split into one @location per element; interpolation modifiers are
// kept; SV_* arrays (SV_ClipDistance) are not split.
//TEST:SIMPLE(filecheck=VERT): -target wgsl -stage vertex -entry vert
//TEST:SIMPLE(filecheck=FRAG): -target wgsl -stage fragment -entry frag
//TEST:SIMPLE(filecheck=FLAT): -target wgsl -stage vertex -entry vertFlat
//TEST:SIMPLE(filecheck=CLIP): -target wgsl -stage vertex -entry vertClip
//TEST:SIMPLE(filecheck=MAX): -target wgsl -stage vertex -entry vertMax
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vert
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry frag
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vertFlat

// TINT: OpEntryPoint

struct V2F
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 offsets[3] : TEXCOORD1;
};

// VERT: @location(0) uv_{{[0-9]+}} : vec2<f32>
// VERT: @location(1) offsets_0_{{[0-9]+}} : vec4<f32>
// VERT: @location(2) offsets_1_{{[0-9]+}} : vec4<f32>
// VERT: @location(3) offsets_2_{{[0-9]+}} : vec4<f32>
// VERT-NOT: @location({{[0-9]+}}) offsets_{{[0-9]+}} : array
V2F vert(float2 p : POSITION)
{
    V2F o;
    o.pos = float4(p, 0, 1);
    o.uv = p;
    o.offsets[0] = p.xyxy;
    o.offsets[1] = p.yxyx;
    o.offsets[2] = p.xxyy;
    return o;
}

// FRAG: @location(1) offsets_0_{{[0-9]+}} : vec4<f32>
// FRAG: @location(2) offsets_1_{{[0-9]+}} : vec4<f32>
// FRAG: @location(3) offsets_2_{{[0-9]+}} : vec4<f32>
float4 frag(V2F i) : SV_Target
{
    return i.offsets[0] + i.offsets[1] * i.offsets[2] + i.uv.xyxy;
}

struct Flat
{
    float4 pos : SV_POSITION;
    nointerpolation uint ids[2] : TEXCOORD0;
};

// FLAT: @interpolate(flat) @location(0)
// FLAT: @interpolate(flat) @location(1)
Flat vertFlat(float2 p : POSITION)
{
    Flat o;
    o.pos = float4(p, 0, 1);
    o.ids[0] = 1;
    o.ids[1] = 2;
    return o;
}

struct Clip
{
    float4 pos : SV_POSITION;
    float cd[2] : SV_ClipDistance;
};

// CLIP: @builtin(clip_distances) cd_{{[0-9]+}} : array<f32, i32(2)>
// CLIP-NOT: cd_{{[0-9]+}}_{{[0-9]+}}
Clip vertClip(float2 p : POSITION)
{
    Clip o;
    o.pos = float4(p, 0, 1);
    o.cd[0] = p.x;
    o.cd[1] = p.y;
    return o;
}

struct Max
{
    float4 pos : SV_POSITION;
    float a[16] : TEXCOORD0;
};

// A 16-element varying array is split into 16 consecutive locations.
// MAX: @location(0) a_0_{{[0-9]+}} : f32
// MAX: @location(15) a_15_{{[0-9]+}} : f32
Max vertMax(float2 p : POSITION)
{
    Max o;
    o.pos = float4(p, 0, 1);
    [unroll] for (int i = 0; i < 16; i++)
        o.a[i] = p.x;
    return o;
}
