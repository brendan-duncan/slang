// out/inout arguments that need an implicit arithmetic conversion use copy-in/copy-out through a
// temporary in HLSL.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry fragMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry fragMain

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

void Blend(inout half3 c) { c = c * (half)0.5; }
void Measure(out float f) { f = 4.0; }
void Scale(inout double3 c) { c = c * 0.5; }

// WGSL: @fragment
// TINT: OpEntryPoint
float4 fragMain(float2 uv : TEXCOORD0) : SV_Target
{
    float3 color = float3(uv, 1);
    Blend(color);
    uint n;
    Measure(n);
    return float4(color, n);
}

[numthreads(1, 1, 1)]
void computeMain()
{
    float3 colorD = float3(2, 4, 8);
    Scale(colorD);          // float3 -> inout double3
    uint n = 99;
    Measure(n);             // float out -> uint
    outputBuffer[0] = colorD.x;
    outputBuffer[1] = colorD.y;
    outputBuffer[2] = colorD.z;
    outputBuffer[3] = (float)n;

    uint2 dims;
    outputBuffer.GetDimensions(dims.x, dims.y);
    outputBuffer[4] = (float)dims.x;
    // CHECK: 1.0
    // CHECK-NEXT: 2.0
    // CHECK-NEXT: 4.0
    // CHECK-NEXT: 4.0
    // CHECK-NEXT: 7.0
}
