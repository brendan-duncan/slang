//TEST:SIMPLE(filecheck=CHECK): -target spirv -entry main -stage domain

// A domain shader reads the position of each control point from the hull shader's SV_Position
// output, which is the Position member of the gl_in builtin array.

struct ControlPoint
{
    float4 pos : SV_Position;
};

struct PatchConstants
{
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
};

struct DSOut
{
    float4 pos : SV_Position;
};

// CHECK: OpEntryPoint TessellationEvaluation
// CHECK: OpDecorate %{{.*}} BuiltIn Position
[domain("tri")]
DSOut main(PatchConstants pc, float3 bary : SV_DomainLocation, const OutputPatch<ControlPoint, 3> patch)
{
    DSOut o;
    o.pos = patch[0].pos * bary.x + patch[1].pos * bary.y + patch[2].pos * bary.z;
    return o;
}
