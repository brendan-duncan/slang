// Reflection names are the source names regardless of -wgsl-minify.
//TEST:REFLECTION(filecheck=REFLECT):-stage compute -entry computeMain -target wgsl -no-codegen -wgsl-minify

// REFLECT: "name": "myLongBufferName"
// REFLECT: "name": "myLongTextureName"
[[vk::binding(0, 0)]] RWStructuredBuffer<float> myLongBufferName;
[[vk::binding(1, 0)]] Texture2D myLongTextureName;

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    myLongBufferName[tid.x] = myLongTextureName.Load(int3(0, 0, 0)).x;
}
