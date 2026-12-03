// HLSL implicitly truncates a wider vector to a narrower one (with warning E30081).
//TEST:SIMPLE(filecheck=WARN): -target spirv -stage fragment -entry main
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry main
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type -entry computeMain

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

Texture2D<float4> tex : register(t0);
SamplerState samp : register(s1);

float3 Tint(float3 c) { return c * 0.5; }

// WARN: warning[E30081]: implicit conversion not recommended
// WGSL: @fragment
// TINT: OpEntryPoint
float4 main(float2 uv : TEXCOORD0, out float depth : SV_Depth) : SV_Target
{
    float4 s = tex.Sample(samp, uv);
    depth = s;
    return float4(Tint(s), 1);
}

[numthreads(1, 1, 1)]
void computeMain()
{
    float4 f4 = float4(1, 2, 3, 4);
    float3 v3 = f4;
    float f = f4;
    float3 f3 = float3(5, 6, 7);
    float2 v2 = f3;
    float3 t = Tint(f4);
    outputBuffer[0] = v3.z;
    outputBuffer[1] = f;
    outputBuffer[2] = v2.y;
    outputBuffer[3] = t.z;
    outputBuffer[4] = v3.x;
    outputBuffer[5] = v2.x;
    // CHECK: 3.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 6.0
    // CHECK-NEXT: 1.5
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 5.0
}
