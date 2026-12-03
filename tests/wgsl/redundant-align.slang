// @align is only emitted where WGSL's natural layout would not produce the same offset (the first
// field keeps it so struct alignment and size are unchanged).
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=VEC3): -target wgsl -stage compute -entry vec3Main

[[vk::binding(0, 0)]] StructuredBuffer<float4> dummy;

struct Particle
{
    float4 position;
    float4 velocity;
    float3 color;
    float  life;
    float2 uv;
    float2 size;
    uint   flags;
};

[[vk::binding(1, 0)]] StructuredBuffer<Particle> src;
[[vk::binding(2, 0)]] RWStructuredBuffer<Particle> dst;

// TINT: OpEntryPoint

// WGSL: struct Particle_std430_{{[0-9]+}}
// WGSL: @align(16) position_{{[0-9]+}} : vec4<f32>,
// WGSL-NEXT: velocity_{{[0-9]+}} : vec4<f32>,
// WGSL-NEXT: color_{{[0-9]+}} : vec3<f32>,
// WGSL-NEXT: life_{{[0-9]+}} : f32,
// WGSL-NEXT: uv_{{[0-9]+}} : vec2<f32>,
// WGSL-NEXT: size_{{[0-9]+}} : vec2<f32>,
// WGSL-NEXT: flags_{{[0-9]+}} : u32,
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    Particle p = src[id.x];
    p.velocity += p.position * 0.5;
    dst[id.x] = p;
}

struct Vec3s
{
    float3 a;
    float3 b;
    float  c;
};
[[vk::binding(3, 0)]] RWStructuredBuffer<Vec3s> v3;

// vec3 members follow the natural WGSL offsets, so only the first field carries @align.
// VEC3: struct Vec3s_std430_{{[0-9]+}}
// VEC3: @align(16) a_{{[0-9]+}} : vec3<f32>,
// VEC3-NEXT: b_{{[0-9]+}} : vec3<f32>,
// VEC3-NEXT: c_{{[0-9]+}} : f32,
[numthreads(1, 1, 1)]
void vec3Main(uint3 id : SV_DispatchThreadID)
{
    v3[id.x].c = v3[id.x].a.x + v3[id.x].b.y;
}
