// -min-precision-as-32bit lowers half / int16 to 32 bit on SPIR-V: no 16-bit types or capability.
//TEST:SIMPLE(filecheck=SPV): -target spirv-asm -min-precision-as-32bit -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=NOOPT): -target spirv-asm -stage compute -entry computeMain

RWStructuredBuffer<half> outBuf;
StructuredBuffer<half> inBuf;
RWByteAddressBuffer rawBuf;

// SPV-NOT: Float16
// SPV-NOT: Int16
// SPV: OpTypeFloat 32
// NOOPT: Float16
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    half4 v = half4(inBuf[tid.x]);
    int16_t s = (int16_t)tid.x;
    outBuf[tid.x] = v.x + (half)s + rawBuf.Load<half>(tid.x * 4);
}
