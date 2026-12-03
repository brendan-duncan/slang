// -wgsl-minify: identifiers are shortened/hashed, whitespace and comments are removed, entry point
// names and @group/@binding/@location attributes are preserved.
//TEST:SIMPLE(filecheck=MIN): -target wgsl -stage fragment -entry main -wgsl-minify
//TEST:SIMPLE(filecheck=PLAIN): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry main -wgsl-minify

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] cbuffer Material
{
    float4 baseColorTint;
    float  roughnessScale;
};
[[vk::binding(10, 0)]] Texture2D albedoTexture;
[[vk::binding(20, 0)]] SamplerState albedoSampler;

struct SurfaceInput
{
    float4 positionCS : SV_Position;
    float2 uvCoordinates : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
};

float3 ComputeDiffuseLighting(float3 normalWS, float3 lightDirection)
{
    float ndotl = saturate(dot(normalize(normalWS), lightDirection));
    return ndotl.xxx;
}

// PLAIN: albedoTexture
// PLAIN: ComputeDiffuseLighting
// MIN-NOT: albedoTexture
// MIN-NOT: ComputeDiffuseLighting
// MIN-NOT: roughnessScale
// MIN: @binding(10)@group(0)var
// MIN: @binding(20)@group(0)var
// MIN: @location(0)
// MIN: @location(1)
// MIN: @fragment fn main(
// MIN-NOT: {{^ +}}
float4 main(SurfaceInput surfaceInput) : SV_Target
{
    float4 c = albedoTexture.Sample(albedoSampler, surfaceInput.uvCoordinates);
    return float4(c.xyz * ComputeDiffuseLighting(surfaceInput.worldNormal, float3(0, 1, 0)) * baseColorTint.xyz * roughnessScale, c.w);
}
