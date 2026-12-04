// A struct of storage textures is passed to a function, and one field of the struct is never
// assigned. Resource legalization splits the struct into one argument per field, so the unassigned
// field becomes an undefined argument. The call must still be specialized to the global textures:
// WGSL storage-texture parameters carry a texel format, and a parameter of the field's type would
// get the default format of `float4` rather than the format of the global passed for it.

//TEST:SIMPLE(filecheck=CHECK): -target wgsl -entry computeMain -stage compute

struct Outputs
{
    RWTexture3D<float4> a;
    RWTexture3D<float4> b;
    RWTexture3D<float4> unused;
};

[format("rgba16f")]
RWTexture3D<float4> gA;
[format("rgba8")]
RWTexture3D<float4> gB;

void store(Outputs o, float4 v, int3 loc)
{
    o.a[loc] = v;
    o.b[loc] = v;
}

[numthreads(4, 4, 4)]
void computeMain(uint3 id: SV_DispatchThreadID)
{
    Outputs o;
    o.a = gA;
    o.b = gB;
    store(o, float4(id, 1), int3(id));
}

// CHECK: var gA{{.*}} : texture_storage_3d<rgba16float, write>;
// CHECK: var gB{{.*}} : texture_storage_3d<rgba8unorm, write>;
// CHECK: fn store
// CHECK-NOT: texture_storage
// CHECK: {
// CHECK: textureStore((gA
// CHECK: textureStore((gB
