// Swizzled stores into RWTexture texels on WGSL: a whole-texel store is a plain textureStore, a
// partial store is a load + store, including for texture arrays.
//TEST:SIMPLE(filecheck=WHOLE): -target wgsl -stage compute -entry whole
//TEST:SIMPLE(filecheck=PART): -target wgsl -stage compute -entry partial
//TEST:SIMPLE(filecheck=ARR): -target wgsl -stage compute -entry partialArray
//TEST:SIMPLE(filecheck=SCALAR): -target wgsl -stage compute -entry scalarTex
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry whole
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry partial
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry partialArray
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry scalarTex

// TINT: OpEntryPoint

[[vk::binding(0, 0), vk::image_format("rgba32f")]] RWTexture2DArray<float4> T;
[[vk::binding(1, 0), vk::image_format("rgba32f")]] RWTexture2D<float4> U;
[[vk::binding(2, 0), vk::image_format("rgba32f")]] RWTexture2D<float4> V;
[[vk::binding(3, 0), vk::image_format("r32f")]] RWTexture2D<float> S;

// WHOLE: texture_storage_2d<rgba32float, write>
// WHOLE-NOT: textureLoad
// WHOLE: textureStore(
[numthreads(8, 8, 1)]
void whole(uint3 id : SV_DispatchThreadID)
{
    U[id.xy].rgba = float4(0, 1, 0, 1);
}

// PART: texture_storage_2d<rgba32float, read_write>
// PART: textureLoad(
// PART: textureStore(
[numthreads(8, 8, 1)]
void partial(uint3 id : SV_DispatchThreadID)
{
    V[id.xy].y = 0.5;
}

// ARR: texture_storage_2d_array<rgba32float, read_write>
// ARR: textureLoad(
// ARR: textureStore(
[numthreads(8, 8, 1)]
void partialArray(uint3 id : SV_DispatchThreadID)
{
    T[id].y = 0.5;
    T[id + uint3(0, 0, 1)].rgba = float4(1, 2, 3, 4);
}

// SCALAR: textureStore(
[numthreads(8, 8, 1)]
void scalarTex(uint3 id : SV_DispatchThreadID)
{
    S[id.xy].x = 2.0;
}
