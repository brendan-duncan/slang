// With column-major layout a cbuffer float4x4 / float3x4 stays a native WGSL matrix with one
// transpose() per use. Row-major, int/half matrices, narrow matrices and structured buffers keep
// the default lowering.
//TEST:SIMPLE(filecheck=NATIVE): -target wgsl -stage vertex -entry nativeMain -matrix-layout-column-major
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry nativeMain -matrix-layout-column-major
//TEST:SIMPLE(filecheck=ROW): -target wgsl -stage vertex -entry nativeMain -matrix-layout-row-major
//TEST:SIMPLE(filecheck=PART): -target wgsl -stage vertex -entry partialMain -matrix-layout-column-major
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry partialMain -matrix-layout-column-major
//TEST:SIMPLE(filecheck=SB): -target wgsl -stage vertex -entry sbMain -matrix-layout-column-major
//TEST:SIMPLE(filecheck=INTM): -target wgsl -stage vertex -entry intMain -matrix-layout-column-major

// TINT: OpEntryPoint

cbuffer PerObject : register(b0)
{
    float4x4 objectToWorld;
    float4   tint;
    float4x4 viewProj;
};

// NATIVE: objectToWorld_{{[0-9]+}} : mat4x4<f32>,
// NATIVE: viewProj_{{[0-9]+}} : mat4x4<f32>,
// NATIVE-NOT: _MatrixStorage_float4x4
// NATIVE: transpose(
// NATIVE: transpose(
// ROW: _MatrixStorage_float4x4
// ROW-NOT: transpose(
float4 nativeMain(float3 pos : POSITION) : SV_Position
{
    float4 w = mul(objectToWorld, float4(pos, 1));
    return mul(viewProj, w) * tint;
}

cbuffer Cam : register(b1)
{
    float4x4 unity_MatrixV;
    float4x3 skin;
};

// PART: transpose(
// PART: [i32(2)]
// PART: transpose(
float4 partialMain(float3 pos : POSITION, int i : TEXCOORD0) : SV_Position
{
    float4 row2 = unity_MatrixV[2];
    float  m01 = unity_MatrixV._m01;
    float4 dyn = unity_MatrixV[i];
    return row2 + m01 + dyn + float4(skin[1], 0);
}

StructuredBuffer<float4x4> palette : register(t1);

// SB: array<{{.*}}>
// SB-NOT: transpose(
float4 sbMain(float3 pos : POSITION) : SV_Position
{
    return mul(palette[0], float4(pos, 1));
}

cbuffer Ints : register(b2)
{
    int4x4 im;
};

// INTM-NOT: mat4x4<i32>
float4 intMain(float3 pos : POSITION) : SV_Position
{
    return float4(im[0]) + float4(pos, 1);
}
