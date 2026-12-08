//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -cpu -output-using-type
//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -vk -output-using-type
//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -wgpu -output-using-type

// Overload resolution reuses its result for calls with the same callee and argument types. Calls
// that differ only in what the key records (integer literal or variable, l-value or not) must
// each still resolve correctly, and repeated calls must give the same result as the first.

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0 0 0 0 0 0 0], stride=4):out,name=output
RWStructuredBuffer<int> output;

int sumOf(float3 v)
{
    return int(v.x + v.y + v.z);
}

// User overloads, including a call from inside one of them, which ranks the candidates by scope
// differently from a call elsewhere.
int twice(int v)
{
    return v * 2;
}
int twice(float v)
{
    return twice(int(v)) + 100;
}

struct Pair
{
    int a;
    int b;

    // A constructor call from inside the type itself.
    Pair swapped() { return Pair(b, a); }
}

int pairValue(Pair p)
{
    return p.a * 10 + p.b;
}

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    float x = 1.0 + float(tid.x);
    int i = -7 + int(tid.x);

    // CHECK: 3
    output[0] = sumOf(float3(x, x, x));
    // CHECK: 3
    output[1] = sumOf(float3(x, x, x));
    // CHECK: 6
    output[2] = sumOf(float3(x, float2(x, 4.0)));

    // CHECK: 5
    output[3] = max(i, 5);
    // CHECK: -7
    output[4] = max(i, i);
    // CHECK: 5
    output[5] = max(i, 5);

    // `out` arguments are l-values.
    float s0, c0, s1, c1;
    sincos(0.0, s0, c0);
    sincos(0.0, s1, c1);
    // CHECK: 1
    output[6] = int(c0 + s0);
    // CHECK: 1
    output[7] = int(c1 + s1);

    // CHECK: 6
    output[8] = twice(3);
    // CHECK: 106
    output[9] = twice(3.0);
    // CHECK: 6
    output[10] = twice(3);

    // CHECK: 12
    output[11] = pairValue(Pair(1, 2));
    // CHECK: 21
    output[12] = pairValue(Pair(1, 2).swapped());
    // CHECK: 34
    output[13] = pairValue(Pair(3, 4));
}
