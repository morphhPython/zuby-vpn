#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    vec2 res;
    float corner;
};

float sdRoundBox2(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2 uv = qt_TexCoord0;
    float aspect = res.x / max(res.y, 1.0);
    vec2 p = vec2(uv.x * aspect, uv.y);
    float t = time;

    // Deep night base: near-black indigo, slightly lifted at the top.
    vec3 col = mix(vec3(0.007, 0.011, 0.036), vec3(0.016, 0.020, 0.062),
                   smoothstep(0.0, 1.0, uv.y));

    // Slow aurora bodies drifting behind the glass.
    vec2 c1 = vec2((0.16 + 0.05 * sin(t * 0.17)) * aspect, 0.18 + 0.06 * cos(t * 0.13));
    vec2 c2 = vec2((0.86 + 0.04 * cos(t * 0.15)) * aspect, 0.14 + 0.08 * sin(t * 0.19));
    vec2 c3 = vec2((0.78 + 0.06 * sin(t * 0.11)) * aspect, 0.88 + 0.05 * cos(t * 0.13));
    vec2 c4 = vec2((0.10 + 0.05 * cos(t * 0.09)) * aspect, 0.84 + 0.06 * sin(t * 0.12));
    vec2 c5 = vec2((0.50 + 0.08 * sin(t * 0.07)) * aspect, 0.45 + 0.10 * cos(t * 0.10));

    float g1 = exp(-dot(p - c1, p - c1) * 2.4);
    float g2 = exp(-dot(p - c2, p - c2) * 3.2);
    float g3 = exp(-dot(p - c3, p - c3) * 2.2);
    float g4 = exp(-dot(p - c4, p - c4) * 2.8);
    float g5 = exp(-dot(p - c5, p - c5) * 4.0);

    col += vec3(0.04, 0.30, 0.72) * g1 * 0.30;
    col += vec3(0.34, 0.14, 0.78) * g2 * 0.26;
    col += vec3(0.78, 0.16, 0.48) * g3 * 0.16;
    col += vec3(0.04, 0.44, 0.44) * g4 * 0.16;
    col += vec3(0.12, 0.22, 0.62) * g5 * 0.10;

    // Faint caustic ribbons - the liquid part of the backdrop.
    float band = sin(p.x * 2.4 + sin(p.y * 2.2 + t * 0.22) * 1.6 + t * 0.10);
    col += vec3(0.14, 0.28, 0.62) * smoothstep(0.60, 1.0, band) * 0.028;
    float band2 = sin(p.y * 3.1 - p.x * 1.3 + sin(p.x * 1.7 - t * 0.19) * 1.4);
    col += vec3(0.22, 0.15, 0.55) * smoothstep(0.72, 1.0, band2) * 0.018;

    // Vignette pulls the edges into the dark.
    vec2 v = uv - vec2(0.5);
    col *= 1.0 - dot(v, v) * 0.72;

    // Dither + fine grain so gradients do not band on 8-bit panels.
    float n = fract(sin(dot(gl_FragCoord.xy + floor(t * 24.0), vec2(12.9898, 78.233))) * 43758.5453);
    col += (n - 0.5) * 0.018;

    vec2 px = uv * res;
    float d = sdRoundBox2(px - res * 0.5, res * 0.5, corner);
    float aa = 1.0 - smoothstep(-0.9, 0.9, d);
    fragColor = vec4(col * aa, aa) * qt_Opacity;
}
