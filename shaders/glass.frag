#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 srcSize;
    vec2 origin;
    vec2 cardSize;
    float radius;
    vec4 tint;
    float time;
};

layout(binding = 1) uniform sampler2D source;

float sdRoundBox(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2 px = qt_TexCoord0 * cardSize;
    vec2 center = cardSize * 0.5;
    float r = min(radius, min(center.x, center.y));
    float d = sdRoundBox(px - center, center, r);
    float aa = 1.0 - smoothstep(-0.9, 0.4, d);
    if (aa <= 0.001) {
        fragColor = vec4(0.0);
        return;
    }

    const float eps = 0.75;
    float dx = sdRoundBox(px + vec2(eps, 0.0) - center, center, r)
             - sdRoundBox(px - vec2(eps, 0.0) - center, center, r);
    float dy = sdRoundBox(px + vec2(0.0, eps) - center, center, r)
             - sdRoundBox(px - vec2(0.0, eps) - center, center, r);
    vec2 n = normalize(vec2(dx, dy) + vec2(1e-6));

    float depth = clamp(-d, 0.0, 1000.0);
    float edge = clamp(depth / 34.0, 0.0, 1.0);
    float lens = pow(1.0 - edge, 2.0);

    // Slow liquid drift, strongest at the rim where refraction bends the
    // backdrop the most - the pane reads as a thick fluid sheet.
    vec2 wob = vec2(sin(px.y * 0.038 + time * 0.55) + sin(px.x * 0.019 - time * 0.37),
                    cos(px.x * 0.034 - time * 0.49) + cos(px.y * 0.021 + time * 0.41));
    vec2 offset = -n * lens * 14.0 + wob * (0.35 + lens * 2.2);

    vec2 sp = origin + px + offset;
    // Chromatic dispersion grows with lens curvature.
    float ca = lens * 2.6;
    vec3 bg;
    bg.r = texture(source, (sp + n * ca) / srcSize).r;
    bg.g = texture(source, sp / srcSize).g;
    bg.b = texture(source, (sp - n * ca) / srcSize).b;

    // Frosted lift with a touch of saturation so the backdrop stays rich
    // through the tint instead of going grey.
    float luma = dot(bg, vec3(0.299, 0.587, 0.114));
    bg = mix(vec3(luma), bg, 1.12);
    vec3 col = bg * 1.09;

    col = mix(col, tint.rgb, clamp(tint.a, 0.0, 1.0));

    // Soft top sheen following the pane.
    float sheen = pow(smoothstep(0.85, 0.0, px.y / max(cardSize.y, 1.0)), 1.6);
    col += vec3(0.86, 0.93, 1.0) * sheen * 0.07;

    // Slow diagonal specular sweep.
    float streakPos = fract(time * 0.045) * (cardSize.x + cardSize.y) - cardSize.y;
    float streak = exp(-pow((px.x + px.y * 0.35 - streakPos) / 90.0, 2.0));
    col += vec3(0.75, 0.88, 1.0) * streak * 0.035 * (0.4 + 0.6 * edge);

    // Rim light from the top-left.
    vec2 lightDir = normalize(vec2(-0.5, -0.86));
    float ld = max(dot(n, lightDir), 0.0);
    float rimBand = smoothstep(0.0, 1.3, depth) * (1.0 - smoothstep(1.8, 6.0, depth));
    col += vec3(1.0) * rimBand * (0.09 + 0.62 * ld);

    // Bottom-right dark bevel for thickness.
    float darkBand = smoothstep(0.0, 2.0, depth) * (1.0 - smoothstep(2.4, 8.0, depth));
    col *= 1.0 - darkBand * 0.16 * (1.0 - ld);

    // Inner glow toward the key light.
    float glow = pow(ld, 3.0) * (1.0 - edge);
    col += vec3(0.62, 0.82, 1.0) * glow * 0.26;

    // Fine grain: frosted material, not a flat blur.
    float grain = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
    col += (grain - 0.5) * 0.012;

    fragColor = vec4(col * aa, aa) * qt_Opacity;
}
