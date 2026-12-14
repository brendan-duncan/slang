// `ResourceDescriptorHeap` and `SamplerDescriptorHeap` on Metal. Each heap is one buffer of 8-byte
// entries (argument buffers tier 2): a texture's or sampler's `gpuResourceID`, or a buffer's
// `gpuAddress`. A typed heap access reads its entry through a pointer cast to the resource type, so
// one buffer serves every resource type.

//TEST:SIMPLE(filecheck=MTL): -target metal -stage compute -entry computeMain -metal-resource-heap-buffer-index 16 -metal-sampler-heap-buffer-index 19
//TEST:SIMPLE(filecheck=AUTO): -target metal -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=FRAG): -target metal -stage fragment -entry fragmentMain -metal-resource-heap-buffer-index 16 -metal-sampler-heap-buffer-index 19

cbuffer Indices
{
    uint textureIndex;
    uint typedBufferIndex;
    uint structuredBufferIndex;
    uint byteAddressBufferIndex;
    uint samplerIndex;
};

RWStructuredBuffer<float4> outputBuffer;

// MTL: {{\[\[}}kernel{{\]\]}} void computeMain
// MTL-DAG: const ulong device* [[A:[A-Za-z0-9_]*slang_resource_heap[A-Za-z0-9_]*]] {{\[\[}}buffer(16){{\]\]}}
// MTL-DAG: const ulong device* [[B:[A-Za-z0-9_]*slang_sampler_heap[A-Za-z0-9_]*]] {{\[\[}}buffer(19){{\]\]}}

// The heaps take the first buffer indices the parameters leave free: `Indices` and `outputBuffer`
// have 0 and 1.
// AUTO: {{\[\[}}kernel{{\]\]}} void computeMain
// AUTO-DAG: slang_resource_heap{{[A-Za-z0-9_]*}} {{\[\[}}buffer(2){{\]\]}}
// AUTO-DAG: slang_sampler_heap{{[A-Za-z0-9_]*}} {{\[\[}}buffer(3){{\]\]}}

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    // MTL-DAG: *(texture2d<float, access::sample> device*)(
    Texture2D texture = ResourceDescriptorHeap[textureIndex];
    // MTL-DAG: *(texturecube<float, access::sample> device*)(
    TextureCube cube = ResourceDescriptorHeap[NonUniformResourceIndex(tid.x)];
    // MTL-DAG: *(texture_buffer<float, access::read> device*)(
    Buffer<float4> typedBuffer = ResourceDescriptorHeap[typedBufferIndex];
    // MTL-DAG: *(const packed_float4 device* device*)(
    StructuredBuffer<float4> structuredBuffer = ResourceDescriptorHeap[structuredBufferIndex];
    // The loaded buffer pointer is indexed, so it is parenthesized before the index.
    // MTL-DAG: (*(const uint32_t device* device*)({{.*}}))[(0U)>>2]
    ByteAddressBuffer byteAddressBuffer = ResourceDescriptorHeap[byteAddressBufferIndex];
    // MTL-DAG: (sampler device*)(
    SamplerState samplerState = SamplerDescriptorHeap[samplerIndex];

    float4 result = texture.SampleLevel(samplerState, float2(0.5, 0.5), 0);
    result += cube.SampleLevel(samplerState, float3(0, 0, 1), 0);
    result += typedBuffer[tid.x] + structuredBuffer[tid.y];
    result += asfloat(byteAddressBuffer.Load(0));
    outputBuffer[0] = result;
}

// FRAG: {{\[\[}}fragment{{\]\]}}
// FRAG-DAG: slang_resource_heap{{[A-Za-z0-9_]*}} {{\[\[}}buffer(16){{\]\]}}
// FRAG-DAG: slang_sampler_heap{{[A-Za-z0-9_]*}} {{\[\[}}buffer(19){{\]\]}}
// FRAG: .sample(
float4 fragmentMain(float4 position : SV_Position) : SV_Target
{
    Texture2D texture = ResourceDescriptorHeap[textureIndex];
    SamplerState samplerState = SamplerDescriptorHeap[samplerIndex];
    return texture.Sample(samplerState, position.xy);
}
