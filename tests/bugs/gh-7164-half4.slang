//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage compute -entry computeMain

// RWTexture2D with a half4 element type on WGSL. WGSL storage textures are f32/i32/u32, so the texture
// is declared by its format and the half4 value is converted to vec4<f32> when stored.
// Formerly rejected with "WGSL supports only f32/i32/u32 type textures".
// GitHub issue: https://github.com/shader-slang/slang/issues/7164

[[vk::image_format("rgba16f")]]
RWTexture2D<half4> textureOut;
// CHECK: texture_storage_2d<rgba16float, write>
// CHECK: textureStore({{.*}}vec4<f32>(

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain(uint3 threadId : SV_DispatchThreadID)
{
    textureOut[threadId.xy] = half4(1, 0, 0, 1);
}
