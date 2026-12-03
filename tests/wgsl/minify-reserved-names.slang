// -wgsl-minify never produces a WGSL keyword/reserved word as an identifier, even when the
// source uses those words as names; the entry point name is preserved. Tint is the oracle.
//TEST:SIMPLE(filecheck=MIN): -target wgsl -stage compute -entry computeMain -wgsl-minify
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain -wgsl-minify

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] RWStructuredBuffer<float> mut;
[[vk::binding(1, 0)]] RWStructuredBuffer<float> max;

struct vec3x { float f32; float mix; };

float abs(vec3x v, float array) { return v.f32 + v.mix + array; }

// MIN: @compute@workgroup_size(1,1,1)fn computeMain(
// MIN-NOT: {{[(:,;{ ]}}mut{{[(:,;{ <]}}
// MIN-NOT: {{[(:,;{ ]}}ptr{{[(:,;{ <]}}
// MIN-NOT: {{[(:,;{ ]}}ref{{[(:,;{ <]}}
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    vec3x v;
    v.f32 = mut[0];
    v.mix = max[0];
    float ptr = abs(v, 1.0);
    float ref = ptr * 2.0;
    float fn = ref + 1.0;
    float enum_ = fn;
    mut[tid.x] = enum_;
    max[tid.x] = ref;
}
