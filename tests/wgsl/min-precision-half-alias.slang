// With -min-precision-as-32bit and -wgsl-half-alias, `half` is written as a WGSL type alias declared
// as f32, so a runtime can redeclare it as f16 (and add `enable f16;`) on devices that support it.
// Buffer contents keep their f32 layout and are cast to and from the alias where they are read.
//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage fragment -entry frag -min-precision-as-32bit -wgsl-half-alias UnityHalf
//TEST:SIMPLE(filecheck=NOALIAS): -target wgsl -stage fragment -entry frag -min-precision-as-32bit

cbuffer CB
{
    min16float4 _Tint;
    min16float4 _Arr[3];
    min16float _Sc[2];
    min16float _Mul;
    min16float3x3 _Rot;
};
Texture2D<min16float4> _MainTex;
SamplerState sampler_MainTex;
StructuredBuffer<min16float4> _Buf;

struct V2F
{
    float4 pos : SV_Position;
    min16float2 uv : TEXCOORD0;
};

// CHECK: alias UnityHalf = f32;
// CHECK-NOT: f16
// CHECK: var _MainTex{{.*}} : texture_2d<f32>;
// CHECK: @align(16) data{{.*}} : array<vec4<f32>, i32(3)>,
// CHECK: @align(16) data{{.*}} : array<vec4<f32>, i32(2)>,
// CHECK: @align(16) data{{.*}} : array<vec4<f32>, i32(3)>,
// CHECK: _Tint{{.*}} : vec4<f32>
// CHECK: _Mul{{.*}} : f32
// CHECK: var<storage, read> _Buf{{.*}} : array<vec4<f32>>;
// CHECK: fwidth({{\(*}}f32(
// CHECK: @location(0) output{{.*}} : vec4<UnityHalf>
// CHECK: @location(0) uv{{.*}} : vec2<UnityHalf>
// CHECK-DAG: vec4<UnityHalf>((textureSample(
// CHECK-DAG: vec4<UnityHalf>(CB{{[A-Za-z_0-9]*}}._Tint
// CHECK-DAG: vec4<UnityHalf>(CB{{[A-Za-z_0-9]*}}._Arr{{[A-Za-z_0-9]*}}.data{{[A-Za-z_0-9]*}}[i32(1)])
// CHECK-DAG: UnityHalf(CB{{[A-Za-z_0-9]*}}.{{U?}}_Sc{{[A-Za-z_0-9]*}}.data{{[A-Za-z_0-9]*}}[i32(1)].x)
// CHECK-DAG: UnityHalf(CB{{[A-Za-z_0-9]*}}._Mul
// CHECK-DAG: mat3x3<UnityHalf>(UnityHalf(CB{{[A-Za-z_0-9]*}}._Rot
// CHECK-DAG: vec4<UnityHalf>(_Buf{{[A-Za-z_0-9]*}}[i32(0)])
// CHECK-DAG: UnityHalf(0.5)

// NOALIAS-NOT: UnityHalf
// NOALIAS-NOT: f16

min16float4 frag(V2F i) : SV_Target
{
    min16float4 c = _MainTex.Sample(sampler_MainTex, i.uv) * _Tint;
    c.rgb = mul(_Rot, c.rgb) * _Mul + fwidth(i.uv.x) * min16float(0.5);
    c += _Buf[0] + _Arr[1] + _Sc[1];
    return c;
}
