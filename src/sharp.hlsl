// Catmull-Rom enlargement: sharper than bilinear, so 1998 pictures and text
// keep their edges. When a texture is made smaller, plain filtering is used.
sampler s : register(s0);
float4 size : register(c0);   // width, height, 1/width, 1/height
float4 sharp(float2 uv) {
    float2 p = uv * size.xy, c = floor(p - .5) + .5, f = p - c;
    float2 w0 = f * (-.5 + f * (1 - .5 * f)), w1 = 1 + f * f * (-2.5 + 1.5 * f);
    float2 w3 = f * f * (-.5 + .5 * f), w2 = 1 - w0 - w1 - w3, w12 = w1 + w2;
    float2 a = (c - 1) * size.zw, b = (c + w2 / w12) * size.zw, d = (c + 2) * size.zw;
    float4 r = tex2D(s, float2(b.x, b.y)) * (w12.x * w12.y);
    r += tex2D(s, float2(b.x, a.y)) * (w12.x * w0.y) + tex2D(s, float2(b.x, d.y)) * (w12.x * w3.y);
    r += tex2D(s, float2(a.x, b.y)) * (w0.x * w12.y) + tex2D(s, float2(d.x, b.y)) * (w3.x * w12.y);
    return r / (w12.x * w12.y + w12.x * (w0.y + w3.y) + w12.y * (w0.x + w3.x));
}
// Opacity of cut-out pictures is only "clear" or "solid" in the game, so its
// edge is a staircase. A wide smooth kernel (cubic B-spline) rounds the stairs,
// and the ramp is then tightened again to about one screen pixel.
float round_edge(float2 uv, float width) {
    float2 p = uv * size.xy - .5, c = floor(p), f = p - c, g = 1 - f;
    float2 w0 = g * g * g / 6, w1 = 2. / 3 - f * f * (2 - f) / 2, w3 = f * f * f / 6, w2 = 1 - w0 - w1 - w3;
    float2 a = (c - .5 + w1 / (w0 + w1)) * size.zw, b = (c + 1.5 + w3 / (w2 + w3)) * size.zw;
    float2 h = w0 + w1;
    float v = lerp(lerp(tex2D(s, b).a, tex2D(s, float2(a.x, b.y)).a, h.x),
                   lerp(tex2D(s, float2(b.x, a.y)).a, tex2D(s, a).a, h.x), h.y);
    return saturate((v - .5) / max(width, .08) + .5);
}
float4 pick(float2 uv) {
    float2 g = fwidth(uv * size.xy); float m = max(g.x, g.y);
    float4 plain = tex2D(s, uv), c = saturate(sharp(uv));
    c = lerp(plain, c, .75);                    // full sharpness makes old pixels look hard
    return m < .99 ? c : plain;
}
float4 cut(float2 uv) {
    float2 g = fwidth(uv * size.xy); float m = max(g.x, g.y);
    float4 c = pick(uv);
    if (m < .99) c.a = round_edge(uv, m * .75);
    return c;
}
float4 mod(float2 uv : TEXCOORD0, float4 c : COLOR0) : COLOR { return pick(uv) * c; }
float4 decal(float2 uv : TEXCOORD0) : COLOR { return pick(uv); }
float4 cutmod(float2 uv : TEXCOORD0, float4 c : COLOR0) : COLOR { return cut(uv) * c; }
float4 cutdecal(float2 uv : TEXCOORD0) : COLOR { return cut(uv); }
// Opacity comes from the picture alone.
float4 alpha(float2 uv : TEXCOORD0, float4 c : COLOR0) : COLOR { return pick(uv) * float4(c.rgb, 1); }
float4 cutalpha(float2 uv : TEXCOORD0, float4 c : COLOR0) : COLOR { return cut(uv) * float4(c.rgb, 1); }
