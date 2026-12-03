// A Texture2D<float> that is comparison-sampled becomes a depth texture; its non-comparison uses
// (SampleLevel, Sample, Load, Gather) are rewritten to the depth-texture forms so the module stays
// valid WGSL. SampleBias / SampleGrad cannot be expressed on a depth texture.
//TEST:SIMPLE(filecheck=LEVEL): -target wgsl -stage fragment -entry levelMain
//TEST:SIMPLE(filecheck=OTHER): -target wgsl -stage fragment -entry otherMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry levelMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry otherMain

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] Texture2D<float> shadowMap;
[[vk::binding(1, 0)]] SamplerComparisonState cmpSampler;
[[vk::binding(2, 0)]] SamplerState pointSampler;

float BlockerSearch(Texture2D<float> tex, float2 uv, float zr)
{
    float d = tex.SampleLevel(pointSampler, uv, 0).r;
    return d < zr ? d : 1.0;
}

float PCF(Texture2D<float> tex, float2 uv, float zr)
{
    return tex.SampleCmpLevelZero(cmpSampler, uv, zr);
}

// LEVEL: texture_depth_2d
// LEVEL: textureSampleLevel(
// LEVEL: textureSampleCompareLevel(
float4 levelMain(float2 uv : TEXCOORD0, float z : TEXCOORD1) : SV_Target
{
    float b = BlockerSearch(shadowMap, uv, z);
    return float4(b, PCF(shadowMap, uv, z), 0, 1);
}

// OTHER: texture_depth_2d
// OTHER: textureSample(
// OTHER: textureLoad(
// OTHER: textureGather(
// OTHER: textureSampleCompare
float4 otherMain(float2 uv : TEXCOORD0, float z : TEXCOORD1) : SV_Target
{
    float a = shadowMap.Sample(pointSampler, uv);
    float l = shadowMap.Load(int3(int2(uv * 4.0), 0));
    float4 g = shadowMap.Gather(pointSampler, uv);
    float c = shadowMap.SampleCmp(cmpSampler, uv, z);
    return float4(a + l, g.x, c, 1);
}
