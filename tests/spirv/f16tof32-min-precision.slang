//TEST:SIMPLE(filecheck=CHECK): -target spirv -entry main -stage compute -min-precision-as-32bit
//TEST:SIMPLE(filecheck=CHECK): -target spirv -entry main -stage compute

// f16tof32 and f32tof16 take and return 32-bit values. With -min-precision-as-32bit the 16-bit
// types are compiled at 32 bits, so the SPIR-V must not go through them.

// CHECK: UnpackHalf2x16
// CHECK: PackHalf2x16
// CHECK-NOT: OpUConvert
// CHECK-NOT: OpFConvert

RWStructuredBuffer<uint4> bits;
RWStructuredBuffer<float4> values;

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    values[0] = float4(f16tof32(bits[0].x), f16tof32(bits[0].yzw));
    bits[1] = uint4(f32tof16(values[1].x), f32tof16(values[1].yzw));
}
