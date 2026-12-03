// WGSL's comparison sampling builtins take only texture_depth_* textures, but HLSL allows comparison
// sampling of an ordinary Texture2D<float>. Such a texture is retyped to its depth flavor
// (inferWGSLDepthTextures), so the output passes WGSL validation.
//TEST:SIMPLE(filecheck=CMP):-target wgsl -stage compute -entry sampleCmpMain
//TEST:SIMPLE(filecheck=GATHER):-target wgsl -stage compute -entry gatherCmpMain
//TEST:SIMPLE(filecheck=GATHEROFF):-target wgsl -stage compute -entry gatherCmpOffsetMain
//TEST:SIMPLE(filecheck=LZOFF):-target wgsl -stage compute -entry sampleCmpLevelZeroOffsetMain
//TEST:SIMPLE(filecheck=SCMP):-target wgsl -stage fragment -entry sampleCmpFragment
//TEST:SIMPLE(filecheck=SCMPOFF):-target wgsl -stage fragment -entry sampleCmpOffsetFragment
// Tint validation of the retyped output.
//TEST:SIMPLE(filecheck=SPV):-target wgsl-spirv-asm -stage fragment -entry sampleCmpFragment
//TEST:SIMPLE(filecheck=SPV):-target wgsl-spirv-asm -stage compute -entry gatherCmpOffsetMain
// A texture declared as a depth texture is unchanged.
//TEST:SIMPLE(filecheck=DEPTH):-target wgsl -stage compute -entry depthMain

Texture2D<float> colorTex;
DepthTexture2D depthTex;
SamplerComparisonState cmpSampler;
RWStructuredBuffer<float4> outputBuffer;

// CMP: var colorTex_{{[0-9]+}} : texture_depth_2d;
// CMP: textureSampleCompareLevel(
[numthreads(1, 1, 1)]
void sampleCmpMain()
{
    outputBuffer[0].x = colorTex.SampleCmpLevelZero(cmpSampler, float2(0.5, 0.5), 0.5);
}

// GATHER: var colorTex_{{[0-9]+}} : texture_depth_2d;
// GATHER: textureGatherCompare(
[numthreads(1, 1, 1)]
void gatherCmpMain()
{
    outputBuffer[0] = colorTex.GatherCmp(cmpSampler, float2(0.5, 0.5), 0.5);
}

// GATHEROFF: var colorTex_{{[0-9]+}} : texture_depth_2d;
// GATHEROFF: textureGatherCompare(
[numthreads(1, 1, 1)]
void gatherCmpOffsetMain()
{
    outputBuffer[0] = colorTex.GatherCmp(cmpSampler, float2(0.5, 0.5), 0.5, int2(1, 0));
}

// LZOFF: var colorTex_{{[0-9]+}} : texture_depth_2d;
// LZOFF: textureSampleCompareLevel(
[numthreads(1, 1, 1)]
void sampleCmpLevelZeroOffsetMain()
{
    outputBuffer[0].x = colorTex.SampleCmpLevelZero(cmpSampler, float2(0.5, 0.5), 0.5, int2(1, 0));
}

// SCMP: var colorTex_{{[0-9]+}} : texture_depth_2d;
// SCMP: textureSampleCompare(
float4 sampleCmpFragment(float4 p: SV_Position) : SV_Target
{
    return colorTex.SampleCmp(cmpSampler, p.xy, 0.5);
}

// SCMPOFF: var colorTex_{{[0-9]+}} : texture_depth_2d;
// SCMPOFF: textureSampleCompare(
float4 sampleCmpOffsetFragment(float4 p: SV_Position) : SV_Target
{
    return colorTex.SampleCmp(cmpSampler, p.xy, 0.5, int2(1, 0));
}

// SPV: OpEntryPoint

// DEPTH: var depthTex_{{[0-9]+}} : texture_depth_2d;
// DEPTH: textureSampleCompareLevel(
[numthreads(1, 1, 1)]
void depthMain()
{
    outputBuffer[0].x = depthTex.SampleCmpLevelZero(cmpSampler, float2(0.5, 0.5), 0.5);
}
