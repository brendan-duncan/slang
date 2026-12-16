//TEST:SIMPLE(filecheck=CHECK):-target spirv-asm -entry frag -stage fragment

// A constant buffer whose array size is an expression of a link-time constant
// (here (N + 3) / 4) gets a binding like one sized by the constant itself.

extern static const bool BIG = false;

static const int N = BIG ? 32 : 16;

cbuffer Direct
{
    float4 a[N];
}

cbuffer Derived
{
    float4 b[(N + 3) / 4];
}

// CHECK-DAG: OpDecorate %Direct DescriptorSet 0
// CHECK-DAG: OpDecorate %Direct Binding 0
// CHECK-DAG: OpDecorate %Derived DescriptorSet 0
// CHECK-DAG: OpDecorate %Derived Binding 1

[shader("fragment")]
float4 frag(nointerpolation int i : TEXCOORD0) : SV_Target
{
    return a[i] + b[i];
}
