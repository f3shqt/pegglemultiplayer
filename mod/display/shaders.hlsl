// One textured rectangle that fills the current viewport.
cbuffer Params : register(b0) {
    float2 sourceSize;  // texture size in texels
    float2 scale;       // screen pixels per texel
    float sharp;        // 0 smooth, 1 sharp
    float3 unused;
};
Texture2D source : register(t0);
SamplerState linearClamp : register(s0);

struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

V VsMain(uint id : SV_VertexID) {
    V o;
    o.uv = float2(id & 1, id >> 1);
    o.pos = float4(o.uv.x * 2 - 1, 1 - o.uv.y * 2, 0, 1);
    return o;
}

float4 PsMain(V i) : SV_Target {
    // Sharp: keep each source pixel solid and blend only across the one screen
    // pixel where two of them meet. Even edges without shimmering at 1.8x.
    float2 p = i.uv * sourceSize;
    float2 cell = floor(p);
    float2 c = p - cell - 0.5;
    float2 solid = 0.5 - 0.5 / max(scale, 1.0);
    float2 f = (c - clamp(c, -solid, solid)) * max(scale, 1.0) + 0.5;
    float2 uv = lerp(i.uv, (cell + f) / sourceSize, sharp);
    return float4(source.Sample(linearClamp, uv).rgb, 1);
}
