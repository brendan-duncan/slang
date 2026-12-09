//TEST:SIMPLE(filecheck=CHECK): -target spirv -fvk-dxc-vertex-instance-id
//TEST:SIMPLE(filecheck=DEFAULT): -target spirv

// With -fvk-dxc-vertex-instance-id, SV_VertexID and SV_InstanceID are VertexIndex and InstanceIndex,
// as in DXC, without the BaseVertex/BaseInstance subtraction and its DrawParameters capability.

// CHECK-NOT: DrawParameters
// CHECK-NOT: BaseInstance
// CHECK-NOT: BaseVertex
// CHECK-NOT: OpISub
// CHECK-DAG: BuiltIn InstanceIndex
// CHECK-DAG: BuiltIn VertexIndex

// DEFAULT: OpCapability DrawParameters
// DEFAULT-DAG: BuiltIn BaseInstance
// DEFAULT-DAG: BuiltIn BaseVertex

[shader("vertex")]
float4 vertMain(int i : SV_InstanceID, int v : SV_VertexID) : SV_Position
{
    return i + v;
}
