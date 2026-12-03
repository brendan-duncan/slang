// Binary operators on vectors of different lengths truncate to the shorter operand in HLSL.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry fragMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry fragMain

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

cbuffer C { float4 a; float2 b; int3 i; uint2 u; };

// WGSL: @fragment
// TINT: OpEntryPoint
float4 fragMain() : SV_Target
{
    float2 s = a + b;
    float2 d = b - a;
    bool2 c = a < b;
    int2 m = i * u;
    float x = (a * b).y;
    return float4(s + d + (float2)c, x, (float)m.x);
}

[numthreads(1, 1, 1)]
void computeMain()
{
    float4 a4 = float4(1, 2, 3, 4);
    float2 b2 = float2(10, 20);
    int4 i4 = int4(1, 2, 3, 4);
    float2 s = a4 + b2;         // float4 + float2 -> float2
    float2 m = b2 * float3(2, 3, 4);   // float2 * float3 -> float2
    bool2 c = a4 < b2;
    float4 acc = float4(0, 0, 0, 0);
    acc.xy += b2;               // swizzled compound assign
    float2 mixed = i4 + b2;     // mixed element type and length
    outputBuffer[0] = s.x;
    outputBuffer[1] = s.y;
    outputBuffer[2] = m.y;
    outputBuffer[3] = c.y ? 1 : 0;
    outputBuffer[4] = acc.y;
    outputBuffer[5] = mixed.y;
    outputBuffer[6] = (a4 * b2).y;
    // CHECK: 11.0
    // CHECK-NEXT: 22.0
    // CHECK-NEXT: 60.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 20.0
    // CHECK-NEXT: 22.0
    // CHECK-NEXT: 40.0
}
