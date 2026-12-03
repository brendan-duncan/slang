// GetDimensions on a storage texture does not by itself make it readable: a write-only texture
// stays `write`, a read texture stays `read`.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain

// TINT: OpEntryPoint

[[vk::binding(0, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> dst;
[[vk::binding(1, 0), vk::image_format("rgba16f")]] RWTexture2D<float4> src;
[[vk::binding(2, 0)]] RWStructuredBuffer<uint> outBuf;

// WGSL-DAG: var dst_{{[0-9]+}} : texture_storage_2d<rgba16float, write>;
// WGSL-DAG: var src_{{[0-9]+}} : texture_storage_2d<rgba16float, read>;
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    uint w, h;
    dst.GetDimensions(w, h);
    float fw, fh;
    src.GetDimensions(fw, fh);
    dst[id.xy] = src[id.xy] * float(w + h);
    outBuf[0] = (uint)fw;
}
