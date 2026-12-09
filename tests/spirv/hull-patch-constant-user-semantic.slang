//TEST:SIMPLE(filecheck=CHECK): -target spirv -entry main -stage hull -fspv-reflect

// With -fspv-reflect, the user-semantic outputs of a hull shader's patch constant function carry
// their semantics, as the domain shader's inputs do, so tools can match the two stages by semantic.

struct ControlPoint
{
    float4 pos : SV_Position;
};

struct PatchConstants
{
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
    float4 center : POSITION;
    float3 normals[2] : NORMAL;
};

// CHECK-DAG: OpDecorateString %{{.*}} UserSemantic "POSITION"
// CHECK-DAG: OpDecorateString %{{.*}} UserSemantic "NORMAL"
PatchConstants patchMain(InputPatch<ControlPoint, 3> patch)
{
    PatchConstants o;
    o.edges[0] = o.edges[1] = o.edges[2] = 1;
    o.inside = 1;
    o.center = (patch[0].pos + patch[1].pos + patch[2].pos) / 3;
    o.normals[0] = o.normals[1] = float3(0, 0, 1);
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("patchMain")]
ControlPoint main(InputPatch<ControlPoint, 3> patch, uint id : SV_OutputControlPointID)
{
    return patch[id];
}
