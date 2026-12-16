// A fragment output field whose Conditional is off takes no render target slot, so a field that is
// present may share its semantic. Without that, the WGSL and Metal legalization moved the present
// field to the next free slot, which put URP's optional GBuffer targets on the wrong attachments.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry frag
//TEST:SIMPLE(filecheck=METAL): -target metal -stage fragment -entry frag
//TEST:SIMPLE(filecheck=SPIRV): -target spirv-asm -stage fragment -entry frag

struct Outs
{
    float4 color : SV_Target0;
    Conditional<float, false> depth : SV_Target1;
    Conditional<float4, true> shadowMask1 : SV_Target1;
    Conditional<float4, false> shadowMask2 : SV_Target2;
}

// WGSL: @location(0) color{{[a-zA-Z_0-9]*}} : vec4<f32>
// WGSL: @location(1) shadowMask1{{[a-zA-Z_0-9]*}} : vec4<f32>
// METAL: color{{[a-zA-Z_0-9]*}} {{\[\[}}color(0){{\]\]}}
// METAL: shadowMask1{{[a-zA-Z_0-9]*}} {{\[\[}}color(1){{\]\]}}
// SPIRV: OpDecorate %entryPointParam_frag_shadowMask1 Location 1
Outs frag(float2 uv : TEXCOORD0)
{
    Outs o;
    o.color = float4(uv, 0, 1);
    o.depth.set(uv.x);
    o.shadowMask1.set(float4(1, 0, 0, 1));
    o.shadowMask2.set(float4(0, 1, 0, 1));
    return o;
}
