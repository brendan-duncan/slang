// SampleBias / SampleGrad on a texture that is also comparison-sampled (so a WGSL depth texture)
// is a diagnosed error rather than invalid WGSL.
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target wgsl -stage fragment -entry biasMain
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target wgsl -stage fragment -entry gradMain

[[vk::binding(0, 0)]] Texture2D<float> shadowMap;
[[vk::binding(1, 0)]] SamplerComparisonState cmpSampler;
[[vk::binding(2, 0)]] SamplerState pointSampler;

// CHECK: E55219
float4 biasMain(float2 uv : TEXCOORD0, float z : TEXCOORD1) : SV_Target
{
    float c = shadowMap.SampleCmp(cmpSampler, uv, z);
    float b = shadowMap.SampleBias(pointSampler, uv, 1.0);
    return float4(c, b, 0, 1);
}

float4 gradMain(float2 uv : TEXCOORD0, float z : TEXCOORD1) : SV_Target
{
    float c = shadowMap.SampleCmp(cmpSampler, uv, z);
    float b = shadowMap.SampleGrad(pointSampler, uv, float2(1, 0), float2(0, 1));
    return float4(c, b, 0, 1);
}
