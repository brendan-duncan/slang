//TEST:SIMPLE(filecheck=CHECK): -target spirv -profile spirv_1_3 -entry computeMain -stage compute
//TEST:SIMPLE(filecheck=CHECK14): -target spirv -profile spirv_1_4 -entry computeMain -stage compute

// select() with a scalar condition and vector operands. Before SPIR-V 1.4 the condition of OpSelect on vectors must
// be a vector with as many components, so the scalar is splatted. From 1.4 a scalar condition is valid as it is.

RWStructuredBuffer<float4> outputBuffer;
RWStructuredBuffer<int> inputBuffer;

[numthreads(1, 1, 1)]
void computeMain()
{
    outputBuffer[0] = select(inputBuffer[0] == 0, float4(0, 0, 0, 1), float4(1, 1, 1, 1));
}

// CHECK: %[[COND:[0-9A-Za-z_]+]] = OpIEqual %bool
// CHECK: %[[SPLAT:[0-9A-Za-z_]+]] = OpCompositeConstruct %v4bool %[[COND]] %[[COND]] %[[COND]] %[[COND]]
// CHECK: OpSelect %v4float %[[SPLAT]]

// CHECK14: %[[COND:[0-9A-Za-z_]+]] = OpIEqual %bool
// CHECK14-NOT: OpCompositeConstruct %v4bool
// CHECK14: OpSelect %v4float %[[COND]]
