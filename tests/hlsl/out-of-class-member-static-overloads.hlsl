// `static` is copied to an out-of-class definition only when the matching in-class declaration is
// static: a static and a non-static overload of different arity resolve independently.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -fhlsl-methods-mutating-by-default -output-using-type
//TEST:SIMPLE(filecheck=TINT): -fhlsl-methods-mutating-by-default -target wgsl-spirv-asm -stage compute -entry computeMain

//TEST_INPUT:ubuffer(data=[0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<uint> outputBuffer;

// TINT: OpEntryPoint
struct S
{
    uint base;
    static uint Make(uint a);
    uint Make(uint a, uint b);
    static uint Both(uint a);
    static uint Both(uint a, uint b);
};

uint S::Make(uint a) { return a + 1u; }
uint S::Make(uint a, uint b) { return base + a + b; }
uint S::Both(uint a) { return a * 2u; }
uint S::Both(uint a, uint b) { return a * b; }

[numthreads(1, 1, 1)]
void computeMain()
{
    S s;
    s.base = 100u;
    outputBuffer[0] = S::Make(1u);
    outputBuffer[1] = s.Make(1u, 2u);
    outputBuffer[2] = S::Both(3u) + S::Both(3u, 4u);
    // CHECK: type: uint32_t
    // CHECK-NEXT: 2
    // CHECK-NEXT: 103
    // CHECK-NEXT: 18
}
