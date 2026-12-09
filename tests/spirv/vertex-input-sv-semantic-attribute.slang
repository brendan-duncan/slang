//TEST:SIMPLE(filecheck=CHECK): -target spirv -entry main -stage vertex -fspv-reflect
//TEST:SIMPLE(filecheck=CLIP): -target spirv -entry clipMain -stage vertex -fspv-reflect
//TEST:SIMPLE(diag=PRIM,exit-code=2): -target spirv -entry primitiveIdMain -stage vertex

// FXC and DXC take SV_Position, SV_ClipDistance, SV_CullDistance, SV_RenderTargetArrayIndex and
// SV_ViewportArrayIndex on a vertex shader input as ordinary vertex attributes: they get a location
// and keep their semantic, rather than failing to compile. SV_VertexID is a vertex-stage system
// value and stays a builtin. Any other SV_ semantic on a vertex input is an error, as in FXC and DXC.

struct VSOut
{
    float4 pos : SV_Position;
    float4 color : COLOR0;
};

// CHECK-DAG: OpDecorate %{{.*}} BuiltIn VertexIndex
// CHECK-DAG: OpDecorate %[[POS:[A-Za-z0-9_]+]] Location 0
// CHECK-DAG: OpDecorateString %[[POS]] UserSemantic "SV_POSITION"
// CHECK-NOT: BuiltIn FragCoord
VSOut main(float4 pos : SV_Position, uint id : SV_VertexID)
{
    VSOut o;
    o.pos = pos;
    o.color = float4(float(id), 0, 0, 1);
    return o;
}

// CLIP: OpDecorate %[[CLIP:[A-Za-z0-9_]+]] Location 0
// CLIP: OpDecorateString %[[CLIP]] UserSemantic "SV_CLIPDISTANCE"
// CLIP-NOT: BuiltIn ClipDistance
float4 clipMain(float clip : SV_ClipDistance0) : SV_Position
{
    return float4(clip, 0, 0, 1);
}

float4 primitiveIdMain(uint id : SV_PrimitiveID) : SV_Position
//PRIM:                     ^^ system value semantic 'SV_PrimitiveID' cannot be used as input in 'vertex' shader stage
{
    return float4(float(id), 0, 0, 1);
}
