#include "common.hlsli"

// Contrast-adaptive sharpening: sharpens less where local contrast is already high,
// so thin vector lines do not ring.
float4 PSMain(FullscreenVaryings i) : SV_Target0
{
    float2 px = g_post.srcSize.zw;
    float3 c = g_src.SampleLevel(g_point, i.uv, 0).rgb;
    float3 n = g_src.SampleLevel(g_point, i.uv + float2(0, -px.y), 0).rgb;
    float3 s = g_src.SampleLevel(g_point, i.uv + float2(0,  px.y), 0).rgb;
    float3 e = g_src.SampleLevel(g_point, i.uv + float2( px.x, 0), 0).rgb;
    float3 w = g_src.SampleLevel(g_point, i.uv + float2(-px.x, 0), 0).rgb;

    float3 lo = min(c, min(min(n, s), min(e, w)));
    float3 hi = max(c, max(max(n, s), max(e, w)));
    float3 amp = saturate(min(lo, 1.0 - hi) / max(hi, 1e-4));
    amp = sqrt(amp);
    float strength = lerp(-0.125, -0.2, saturate(g_post.params.x));
    float3 wgt = amp * strength;
    float3 r = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
    return float4(saturate(r), 1.0);
}
