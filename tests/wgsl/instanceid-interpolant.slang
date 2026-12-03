// SV_InstanceID carried from the vertex to the fragment stage is a plain interpolant with a
// @location; the vertex input SV_InstanceID stays @builtin(instance_index).
//TEST:SIMPLE(filecheck=VERT): -target wgsl -stage vertex -entry vert
//TEST:SIMPLE(filecheck=FRAG): -target wgsl -stage fragment -entry frag
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vert
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry frag

// TINT: OpEntryPoint

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
    uint   id  : SV_InstanceID;
};

// VERT: @location(1) {{[a-zA-Z_0-9]+}} : u32
// VERT: @builtin(instance_index)
VSOut vert(float3 p : POSITION, uint iid : SV_InstanceID)
{
    VSOut o;
    o.pos = float4(p, 1);
    o.uv = p.xy;
    o.id = iid;
    return o;
}

// FRAG-NOT: @builtin(instance_index)
// FRAG: @location(1) {{.*}} : u32
float4 frag(VSOut i) : SV_Target
{
    return float4(i.uv, (float)i.id, 1);
}
