// With -fvk-use-scalar-layout, WGSL structured buffers use tightly packed (D3D)
// element layout: vectors and matrices are stored as scalar arrays, so a float3
// is 12 bytes and a float3x4 48 bytes, instead of padding to WGSL's std430 alignment.

//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain -fvk-use-scalar-layout
//TEST:COMPARE_COMPUTE(targets=wgpu, filecheck-buffer=BUF):-output-using-type -xslang -fvk-use-scalar-layout

struct Pair
{
    float3 a;
    float3 b;
};

struct Instance
{
    row_major float3x4 rm;
    column_major float3x4 cm;
    float color;
    float frame;
};

//TEST_INPUT:set pairs = ubuffer(data=[1.0 2.0 3.0 4.0 5.0 6.0 7.0 8.0 9.0 10.0 11.0 12.0], stride=24)
StructuredBuffer<Pair> pairs;

//TEST_INPUT:set instances = ubuffer(data=[1.0 2.0 3.0 4.0 5.0 6.0 7.0 8.0 9.0 10.0 11.0 12.0 13.0 14.0 15.0 16.0 17.0 18.0 19.0 20.0 21.0 22.0 23.0 24.0 25.0 26.0 101.0 102.0 103.0 104.0 105.0 106.0 107.0 108.0 109.0 110.0 111.0 112.0 113.0 114.0 115.0 116.0 117.0 118.0 119.0 120.0 121.0 122.0 123.0 124.0 125.0 126.0], stride=104)
StructuredBuffer<Instance> instances;

//TEST_INPUT:set vectors = ubuffer(data=[1.0 2.0 3.0 4.0 5.0 6.0], stride=12)
RWStructuredBuffer<float3> vectors;

//TEST_INPUT:set outputBuffer = out ubuffer(data=[0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0], stride=4)
RWStructuredBuffer<float> outputBuffer;

// WGSL: array<array<f32, 3{{.*}}>>
// WGSL-NOT: vec3<f32>, 4
// WGSL-NOT: @align(16)

// BUF: type: float
// BUF-NEXT: 2.0
// BUF-NEXT: 6.0
// BUF-NEXT: 7.0
// BUF-NEXT: 18.0
// BUF-NEXT: 25.0
// BUF-NEXT: 26.0
// BUF-NEXT: 20.0
// BUF-NEXT: 2.0
// BUF-NEXT: 10.0
// BUF-NEXT: 0.0
// BUF-NEXT: 8.0
// BUF-NEXT: 12.0
// BUF-NEXT: 107.0
// BUF-NEXT: 118.0
// BUF-NEXT: 125.0
// BUF-NEXT: 126.0
// BUF-NEXT: 21.0
// BUF-NEXT: 5.0
// BUF-NEXT: 11.0
// BUF-NEXT: 0.0

[numthreads(2, 1, 1)]
void computeMain(uint i : SV_GroupIndex)
{
    Instance inst = instances[i];
    uint o = i * 10;
    outputBuffer[o + 0] = pairs[i].a.y;
    outputBuffer[o + 1] = pairs[i].b.z;
    outputBuffer[o + 2] = inst.rm[1][2];
    outputBuffer[o + 3] = inst.cm[2][1];
    outputBuffer[o + 4] = inst.color;
    outputBuffer[o + 5] = inst.frame;

    // Swizzled store into a tightly packed float3 element.
    vectors[i].zx = float2(10.0, 20.0) + float(i);
    float3 v = vectors[i];
    outputBuffer[o + 6] = v.x;
    outputBuffer[o + 7] = v.y;
    outputBuffer[o + 8] = v.z;
}
