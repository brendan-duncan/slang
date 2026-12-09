//TEST:SIMPLE(filecheck=CHECK): -target hlsl -entry main -stage fragment -preserve-shader-parameter-names
//TEST:SIMPLE(filecheck=DEFAULT): -target hlsl -entry main -stage fragment

// -preserve-shader-parameter-names keeps the declared names of global shader parameters and the
// fields of their constant buffers in HLSL output, so that the downstream compiler's reflection
// reports them.

Texture2D _MainTex;
SamplerState sampler_MainTex;

cbuffer UnityPerMaterial
{
    float4 _Color;
    float _Cutoff;
};

// CHECK-DAG: Texture2D<float4 > _MainTex
// CHECK-DAG: SamplerState sampler_MainTex
// CHECK-DAG: float4 _Color
// CHECK-DAG: float _Cutoff
// CHECK-NOT: _MainTex_0
// DEFAULT: _MainTex_0
float4 main(float2 uv : TEXCOORD0) : SV_Target
{
    float4 c = _MainTex.Sample(sampler_MainTex, uv) * _Color;
    clip(c.a - _Cutoff);
    return c;
}
