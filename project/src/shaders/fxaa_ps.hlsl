#include "common.hlsli"

// Post-process edge anti-aliasing (luma-edge blend, in the spirit of FXAA).
// Finds the local edge direction from luma differences and blends along it.
float4 PSMain(FullscreenVaryings i) : SV_Target0
{
    float2 px = g_post.srcSize.zw;
    float3 c  = g_src.SampleLevel(g_point, i.uv, 0).rgb;
    float lc = Luma(c);
    float ln = Luma(g_src.SampleLevel(g_point, i.uv + float2(0, -px.y), 0).rgb);
    float ls = Luma(g_src.SampleLevel(g_point, i.uv + float2(0,  px.y), 0).rgb);
    float le = Luma(g_src.SampleLevel(g_point, i.uv + float2( px.x, 0), 0).rgb);
    float lw = Luma(g_src.SampleLevel(g_point, i.uv + float2(-px.x, 0), 0).rgb);

    float lo = min(lc, min(min(ln, ls), min(le, lw)));
    float hi = max(lc, max(max(ln, ls), max(le, lw)));
    float contrast = hi - lo;
    if (contrast < max(0.0312, hi * 0.125))
        return float4(c, 1.0);

    float lne = Luma(g_src.SampleLevel(g_point, i.uv + float2( px.x, -px.y), 0).rgb);
    float lnw = Luma(g_src.SampleLevel(g_point, i.uv + float2(-px.x, -px.y), 0).rgb);
    float lse = Luma(g_src.SampleLevel(g_point, i.uv + float2( px.x,  px.y), 0).rgb);
    float lsw = Luma(g_src.SampleLevel(g_point, i.uv + float2(-px.x,  px.y), 0).rgb);

    // Gradient across the edge; the blend runs perpendicular to it.
    float2 dir;
    dir.x = -((lnw + lne) - (lsw + lse));
    dir.y =  ((lnw + lsw) - (lne + lse));
    float reduce = max((ln + ls + le + lw) * 0.03125, 1.0 / 128.0);
    float scale = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * scale, -8.0, 8.0) * px;

    float3 a = 0.5 * (g_src.SampleLevel(g_linear, i.uv + dir * (1.0 / 3.0 - 0.5), 0).rgb +
                      g_src.SampleLevel(g_linear, i.uv + dir * (2.0 / 3.0 - 0.5), 0).rgb);
    float3 b = a * 0.5 + 0.25 * (g_src.SampleLevel(g_linear, i.uv - dir * 0.5, 0).rgb +
                                 g_src.SampleLevel(g_linear, i.uv + dir * 0.5, 0).rgb);
    float lb = Luma(b);
    return float4((lb < lo || lb > hi) ? a : b, 1.0);
}
