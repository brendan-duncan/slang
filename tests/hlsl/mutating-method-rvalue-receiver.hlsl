// A default-mutating method called on an r-value receiver (a function result) mutates a temporary
// copy instead of being an error.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -fhlsl-methods-mutating-by-default -output-using-type
//TEST:SIMPLE(filecheck=SPV): -fhlsl-methods-mutating-by-default -target spirv -stage fragment -entry fragMain

//TEST_INPUT:ubuffer(data=[0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

struct Tex
{
    float2 scale;
    float2 Get(float2 uv) { scale = scale * 2.0; return uv * scale; }
};

Tex MakeTex(float s) { Tex t; t.scale = float2(s, s); return t; }

// SPV: OpEntryPoint
float4 fragMain(float2 uv : TEXCOORD0) : SV_Target
{
    return float4(MakeTex(0.5).Get(uv), 0, 1);
}

[numthreads(1, 1, 1)]
void computeMain()
{
    Tex orig = MakeTex(0.5);
    float2 a = MakeTex(0.5).Get(float2(1, 1));
    float2 b = orig.Get(float2(1, 1));
    float2 c = orig.Get(float2(1, 1));
    outputBuffer[0] = a.x;
    outputBuffer[1] = b.x;
    outputBuffer[2] = c.x;
    // CHECK: 1
    // CHECK-NEXT: 1
    // CHECK-NEXT: 2
}
