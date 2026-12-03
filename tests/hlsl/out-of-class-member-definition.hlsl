// Out-of-class member function definitions (`T S::f() {}`), including statics, overloads,
// namespace-qualified and nested qualifiers, and bodies that use the struct's members.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -fhlsl-methods-mutating-by-default -output-using-type
//TEST:SIMPLE(filecheck=SPV): -fhlsl-methods-mutating-by-default -target spirv -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=WGSL): -fhlsl-methods-mutating-by-default -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -fhlsl-methods-mutating-by-default -target wgsl-spirv-asm -stage compute -entry computeMain

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<uint> outputBuffer;

// SPV: OpEntryPoint
// WGSL: @compute
// TINT: OpEntryPoint

namespace Threading
{
    struct Wave
    {
        uint indexW;
        uint GetIndex();
        void Init(uint i);
        uint AllEqual(float v);
        uint AllEqual(uint v);
        static uint Twice(uint v);
        Later MakeLater();
    };
    struct Later { uint v; };
    struct Group
    {
        static uint Xor(uint v);
    };
    namespace Inner
    {
        struct Deep { uint k; uint Get(); };
    }
}

namespace Threading
{
    uint Wave::GetIndex() { return indexW; }
    void Wave::Init(uint i) { indexW = i; }
    uint Wave::AllEqual(float v) { return v == 0.0 ? 1u : 0u; }
    uint Wave::AllEqual(uint v) { return v == GetIndex() ? 1u : 0u; }
    uint Wave::Twice(uint v) { return v * 2u; }
    Later Wave::MakeLater() { Later l; l.v = indexW + 100u; return l; }
    uint Group::Xor(uint v) { return v ^ 3u; }
    uint Inner::Deep::Get() { return k + 7u; }
}

struct Local { uint a; uint Sum(uint b); };
uint Local::Sum(uint b) { return a + b; }

[numthreads(1, 1, 1)]
void computeMain()
{
    Threading::Wave w;
    w.Init(5u);
    outputBuffer[0] = w.GetIndex();
    outputBuffer[1] = w.AllEqual(1.0) + w.AllEqual(5u) * 10u;
    outputBuffer[2] = Threading::Wave::Twice(21u);
    outputBuffer[3] = w.MakeLater().v;
    outputBuffer[4] = Threading::Group::Xor(4u);
    Threading::Inner::Deep d;
    d.k = 1u;
    outputBuffer[5] = d.Get();
    Local l;
    l.a = 3u;
    outputBuffer[6] = l.Sum(4u);
    // CHECK: type: uint32_t
    // CHECK-NEXT: 5
    // CHECK-NEXT: 10
    // CHECK-NEXT: 42
    // CHECK-NEXT: 105
    // CHECK-NEXT: 7
    // CHECK-NEXT: 8
    // CHECK-NEXT: 7
}
