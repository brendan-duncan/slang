// Partial stores into a storage texture preserve the untouched components; a whole-texel swizzled
// store replaces the texel.
// (Runs on Vulkan only: WebGPU has no read_write storage access for rgba32float.)
//TEST:COMPARE_COMPUTE(targets=vk, filecheck-buffer=CHECK): -output-using-type

//TEST_INPUT: RWTexture2D(format=RGBA32Float, size=4, content = one, mipMaps = 1):name partialTex
RWTexture2D<float4> partialTex;
//TEST_INPUT: RWTexture2D(format=RGBA32Float, size=4, content = one, mipMaps = 1):name wholeTex
RWTexture2D<float4> wholeTex;

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

[numthreads(1, 1, 1)]
void computeMain()
{
    partialTex[uint2(0, 0)].y = 5.0;
    wholeTex[uint2(0, 0)].rgba = float4(2, 3, 4, 5);
    float4 p = partialTex[uint2(0, 0)];
    float4 w = wholeTex[uint2(0, 0)];
    outputBuffer[0] = p.x;
    outputBuffer[1] = p.y;
    outputBuffer[2] = p.z;
    outputBuffer[3] = p.w;
    outputBuffer[4] = w.x;
    outputBuffer[5] = w.y;
    outputBuffer[6] = w.z;
    outputBuffer[7] = w.w;
    // CHECK: type: float
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 5.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 2.0
    // CHECK-NEXT: 3.0
    // CHECK-NEXT: 4.0
    // CHECK-NEXT: 5.0
}
