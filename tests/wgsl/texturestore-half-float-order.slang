// Float RWTexture stores emit vec4<f32>, never vec4<f16>, with and without -min-precision-as-32bit.
// A half texture is only accepted with the option (WGSL storage textures are f32/i32/u32), where it stores vec4<f32>.
//TEST:SIMPLE(filecheck=FLOAT): -target wgsl -stage compute -entry floatMain
//TEST:SIMPLE(filecheck=FLOAT): -target wgsl -min-precision-as-32bit -stage compute -entry floatMain
//TEST:SIMPLE(filecheck=HALF32): -target wgsl -min-precision-as-32bit -stage compute -entry halfMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry floatMain

RWTexture2D<float> t1 : register(u0);
RWTexture2D<float2> t2 : register(u1);
RWTexture2D<float3> t3 : register(u2);
RWTexture2DArray<float2> t4 : register(u3);
RWTexture2D<half> h1 : register(u4);

// TINT: OpEntryPoint

// FLOAT-NOT: f16
// FLOAT: textureStore({{.*}}vec4<f32>(
// FLOAT: textureStore({{.*}}vec4<f32>(
// FLOAT: textureStore({{.*}}vec4<f32>(
// FLOAT: textureStore({{.*}}vec4<f32>(
// FLOAT-NOT: f16
[numthreads(8, 8, 1)]
void floatMain(uint3 id : SV_DispatchThreadID)
{
    t1[id.xy] = 1.0;
    t2[id.xy] = float2(1, 2);
    t3[id.xy] = float3(1, 2, 3);
    t4[id] = float2(1, 2);
}

// HALF32-NOT: f16
// HALF32: textureStore({{.*}}vec4<f32>(
[numthreads(8, 8, 1)]
void halfMain(uint3 id : SV_DispatchThreadID)
{
    h1[id.xy] = (half)1.0;
}
