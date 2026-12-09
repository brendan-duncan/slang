//TEST:SIMPLE(filecheck=CHECK): -target spirv -profile spirv_1_3 -entry computeMain -stage compute
//TEST:SIMPLE(filecheck=SPV15): -target spirv -profile spirv_1_5 -entry computeMain -stage compute

// SPIR-V 1.3 targets Vulkan 1.1, so integer dot products don't use SPV_KHR_integer_dot_product there.

// CHECK-NOT: SPV_KHR_integer_dot_product
// CHECK-NOT: OpSDot
// CHECK-NOT: OpUDot
// CHECK: OpIMul

// SPV15: OpExtension "SPV_KHR_integer_dot_product"
// SPV15-DAG: OpSDot
// SPV15-DAG: OpUDot

RWStructuredBuffer<int> outputBuffer;

[numthreads(1, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    int3 a = int3(id);
    outputBuffer[0] = dot(a, int3(1, 2, 3));
    outputBuffer[1] = int(dot(id.xy, uint2(4, 5)));
}
