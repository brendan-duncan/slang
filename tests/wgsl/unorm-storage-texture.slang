// unorm/snorm element types on storage textures are accepted on WGSL (they are float values).
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] RWTexture3D<unorm float4> outU;
[[vk::binding(1, 0)]] RWTexture2D<snorm float4> outS;
[[vk::binding(2, 0)]] RWTexture2D<unorm float2> outU2;
[[vk::binding(3, 0), vk::image_format("rgba8")]] RWTexture2D<unorm float4> outFmt;

// WGSL-DAG: texture_storage_3d<{{[a-z0-9]+}}, write>
// WGSL-DAG: texture_storage_2d<{{[a-z0-9]+}}, write>
// WGSL: textureStore(
[numthreads(4, 4, 4)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    outU[id] = float4(1, 0, 0, 1);
    outS[id.xy] = float4(-1, 0, 0, 1);
    outU2[id.xy] = float2(0.5, 0.25);
    outFmt[id.xy] = float4(1, 1, 1, 1);
}
