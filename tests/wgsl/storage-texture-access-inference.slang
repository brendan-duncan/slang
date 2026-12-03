// WGSL storage-texture access follows usage: write-only -> write, read-only -> read, both ->
// read_write; textures passed to a shared helper are grouped.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=HELP): -target wgsl -stage compute -entry helperMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry helperMain

// TINT: OpEntryPoint

[[vk::binding(0, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> wo16;
[[vk::binding(1, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> ro16;
[[vk::binding(2, 0), vk::image_format("rgba8")]] RWTexture2D<float4> wo8;
[[vk::binding(3, 0), vk::image_format("rgb10a2")]] RWTexture2D<float4> wo10;
[[vk::binding(4, 0), vk::image_format("r32f")]] RWTexture2D<float> rw32;
[[vk::binding(5, 0), vk::image_format("rgba16f")]] RWTexture2DArray<float4> woArr;
[[vk::binding(6, 0), vk::image_format("rgba16f")]] RWTexture3D<float4> wo3D;
[[vk::binding(7, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> shared0;
[[vk::binding(8, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> shared1;

// WGSL-DAG: texture_storage_2d<rgba16float, write>
// WGSL-DAG: texture_storage_2d<rgba16float, read>
// WGSL-DAG: texture_storage_2d<rgba8unorm, write>
// WGSL-DAG: texture_storage_2d<rgba32float, write>
// WGSL-DAG: texture_storage_2d<r32float, read_write>
// WGSL-DAG: texture_storage_2d_array<rgba16float, write>
// WGSL-DAG: texture_storage_3d<rgba16float, write>
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    wo16[id.xy] = float4(id.xy / 64.0, 0, 1);
    wo8[id.xy] = float4(1, 0, 0, 1);
    wo10[id.xy] = float4(0, 1, 0, 1);
    rw32[id.xy] = rw32[id.xy] + 1.0;
    woArr[id] = float4(1, 2, 3, 4);
    wo3D[id] = float4(1, 2, 3, 4);
    wo16[id.xy + uint2(1, 0)] = ro16[id.xy];
}

float4 LoadIt(RWTexture2D<float4> t, uint2 p) { return t[p]; }
void StoreIt(RWTexture2D<float4> t, uint2 p, float4 v) { t[p] = v; }

// HELP-DAG: texture_storage_2d<rgba16float, read>
// HELP-DAG: texture_storage_2d<rgba16float, write>
[numthreads(8, 8, 1)]
void helperMain(uint3 id : SV_DispatchThreadID)
{
    StoreIt(shared1, id.xy, LoadIt(shared0, id.xy) * 2.0);
}
