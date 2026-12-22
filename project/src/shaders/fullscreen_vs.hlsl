#include "common.hlsli"

// One triangle that covers the viewport; no vertex buffer.
FullscreenVaryings VSMain(uint id : SV_VertexID)
{
    FullscreenVaryings o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
