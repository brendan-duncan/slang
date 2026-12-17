//TEST:SIMPLE(filecheck=HLSL): -target hlsl -profile sm_6_5 -entry main -stage compute
//TEST:SIMPLE(filecheck=SPIRV): -target spirv-asm -entry main -stage compute

// A ray query held in a struct is split out into a variable of its own: DXC allocates a ray
// query only for a `RayQuery` variable, and SPIR-V forbids opaque types in structs.

// HLSL: struct Wrap
// HLSL-NOT: RayQuery
// HLSL: };
// HLSL: RayQuery<0U > [[Q:[A-Za-z0-9_]+]];
// HLSL: Wrap_Init{{.*}}[[Q]]
// HLSL: RayQuery<0U >{{ +}}[[QA:[A-Za-z0-9_]+]][2{{L?}}];
// HLSL: [[QA]][{{.*}}].TraceRayInline
// SPIRV: [[RQ:%[A-Za-z0-9_]+]] = OpTypeRayQueryKHR
// SPIRV-NOT: OpTypeStruct {{.*}}[[RQ]]
// SPIRV: OpRayQueryInitializeKHR

RaytracingAccelerationStructure scene;
RWStructuredBuffer<uint> outBuf;

struct Wrap<let F : uint>
{
    uint tag;
    RayQuery<F> q;

    [mutating]
    void Init(RaytracingAccelerationStructure s, RayDesc r)
    {
        q.TraceRayInline(s, RAY_FLAG_NONE, 0xFF, r);
    }
    [mutating]
    bool Proceed() { return q.Proceed(); }
    uint Status() { return q.CommittedStatus() + tag; }
}

struct WrapArray
{
    RayQuery<RAY_FLAG_NONE> q[2];
}

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    RayDesc r = { float3(0, 0, 0), 0.0, float3(0, 0, 1), 1.0 };

    Wrap<RAY_FLAG_NONE> w;
    w.tag = id.x;
    w.Init(scene, r);
    while (w.Proceed())
    {
    }
    outBuf[0] = w.Status();

    WrapArray a;
    a.q[id.x & 1].TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, r);
    a.q[id.x & 1].Proceed();
    outBuf[1] = a.q[id.x & 1].CommittedStatus();
}
