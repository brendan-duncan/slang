// CalculateLevelOfDetail(Unclamped) on WGSL is computed from derivatives of uv * texture dimensions.
//TEST:SIMPLE(filecheck=LOD2D): -target wgsl -stage fragment -entry lod2D
//TEST:SIMPLE(filecheck=LOD3D): -target wgsl -stage fragment -entry lod3D
//TEST:SIMPLE(filecheck=LODCUBE): -target wgsl -stage fragment -entry lodCube
//TEST:SIMPLE(filecheck=LOD1D): -target wgsl -stage fragment -entry lod1D
//TEST:SIMPLE(filecheck=LODARR): -target wgsl -stage fragment -entry lodArray
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry lod2D
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry lod3D
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry lodCube
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry lod1D
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry lodArray

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] Texture1D tex1;
[[vk::binding(1, 0)]] Texture2D tex2;
[[vk::binding(2, 0)]] Texture3D tex3;
[[vk::binding(3, 0)]] TextureCube texC;
[[vk::binding(4, 0)]] Texture2DArray texA;
[[vk::binding(5, 0)]] SamplerState samp;

// LOD2D: dpdx(
// LOD2D: log2(
float4 lod2D(float2 uv : TEXCOORD0) : SV_Target
{
    float a = tex2.CalculateLevelOfDetail(samp, uv);
    float b = tex2.CalculateLevelOfDetailUnclamped(samp, uv);
    return float4(a, b, 0, 1);
}

// LOD3D: dpdx(
// LOD3D: log2(
float4 lod3D(float3 uv : TEXCOORD0) : SV_Target
{
    return float4(tex3.CalculateLevelOfDetail(samp, uv), tex3.CalculateLevelOfDetailUnclamped(samp, uv), 0, 1);
}

// LODCUBE: dpdx(
// LODCUBE: log2(
float4 lodCube(float3 uv : TEXCOORD0) : SV_Target
{
    return float4(texC.CalculateLevelOfDetail(samp, uv), texC.CalculateLevelOfDetailUnclamped(samp, uv), 0, 1);
}

// LOD1D: dpdx(
// LOD1D: log2(
float4 lod1D(float uv : TEXCOORD0) : SV_Target
{
    return float4(tex1.CalculateLevelOfDetail(samp, uv), tex1.CalculateLevelOfDetailUnclamped(samp, uv), 0, 1);
}

// LODARR: dpdx(
// LODARR: log2(
float4 lodArray(float3 uv : TEXCOORD0) : SV_Target
{
    return float4(texA.CalculateLevelOfDetail(samp, uv.xy), texA.CalculateLevelOfDetailUnclamped(samp, uv.xy), 0, 1);
}
