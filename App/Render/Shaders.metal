// Dihedra: the kaleidoscope.
//
// Two mirrors meeting at angle pi/k produce a dihedral pattern with 2k
// images. When k is not a whole number the last wedge is cut short and a
// seam appears at 6 o'clock, which is the visual twin of the inharmonic FM
// sound between detents. The thumb's rough feedback pulls the sound flat,
// and the seam opens with it (the core lowers foldK).
//
// The picture holds still under the fingers. A strike sends a ring of light
// out from the finger in the note's color, bending the picture as it
// passes like a struck surface; a held finger glows; and the fastest stroke
// drags the picture around it in a wake. All of it happens in the first
// wedge, so every mirror repeats it.
//
// Behind the mirrors sits each instrument's look, crossing over when the
// instrument changes: stained glass for the glass, hammered bronze for the
// bells, threads on a loom for the strings. Or the camera: the renderer
// builds one pipeline for each source with the kCamera function constant,
// and the camera one fades from the looks with sourceMix.
#include <metal_stdlib>
#include "DHShaderTypes.h"

using namespace metal;

constant bool kCamera [[function_constant(0)]];

// Camera units per half of its shorter side. At k = 1 this fills the screen's
// width with the camera's.
constant float kCameraScale = 0.8;

// The wake around a finger: how far it reaches, and how far it drags the
// picture, which is the stroke's speed times kWakeSeconds, eased to at most
// kWakeMax. Below about 1.1 times the reach the drag never folds the picture
// over itself.
constant float kWakeReach = 0.35;
constant float kWakeSeconds = 0.15;
constant float kWakeMax = 0.25;

// A ring's width, how far it bends the picture as it passes, and how bright
// it is at the strike. A glow's reach and brightness.
constant float kRingWidth = 0.045;
constant float kRingBend = 0.03;
constant float kRingBright = 0.55;
constant float kGlowReach = 0.12;
constant float kGlowBright = 0.35;

struct VertexOut {
  float4 position [[position]];
};

// One triangle that covers the screen; no vertex buffer needed.
vertex VertexOut dh_vertex(uint vid [[vertex_id]]) {
  const float2 p = float2(float((vid << 1) & 2), float(vid & 2));
  VertexOut out;
  out.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
  return out;
}

static float2 dihedral_fold(float2 p, float k) {
  const float r = length(p);
  // Angle from straight up, clockwise, in (0, 2pi]. The wrap sits at 6 o'clock.
  const float a = atan2(p.x, p.y) + M_PI_F;
  const float w = M_PI_F / k;
  float m = fmod(a, 2.0 * w);
  if (m > w) m = 2.0 * w - m;
  return r * float2(cos(m), sin(m));
}

// The folded point f, dragged by the wake around the folded finger. The
// stroke's speed sets the drag, so it eases out as the stroke coasts to a
// stop.
static float2 wake(float2 f, float k, constant DHUniforms& u) {
  const float2 v = float2(u.wakeVX, u.wakeVY);
  const float speed = length(v);
  if (speed < 1e-4) return f;
  const float2 d = f - dihedral_fold(float2(u.wakeX, u.wakeY), k);
  const float reach = exp(-dot(d, d) / (kWakeReach * kWakeReach));
  const float drag = kWakeMax * tanh(speed * kWakeSeconds / kWakeMax);
  return f - v * (drag / speed * reach);
}

// The rings bend the folded point f as they pass, outward just ahead of
// each ring and inward just behind it.
static float2 ring_bend(float2 f, float k, constant DHVoiceLight* lights) {
  float2 bent = f;
  for (int i = 0; i < DH_VOICE_LIGHTS; ++i) {
    const DHVoiceLight l = lights[i];
    if (l.ringLight <= 0.0) continue;
    const float2 d = f - dihedral_fold(float2(l.ringX, l.ringY), k);
    const float r = length(d);
    const float x = (r - l.ringRadius) / kRingWidth;
    bent += d / max(r, 1e-4) * (kRingBend * l.ringLight * x * exp(-x * x));
  }
  return bent;
}

static float3 rainbow(float t) {
  return 0.5 + 0.5 * cos(6.28318530718 * (t + float3(0.00, 0.33, 0.67)));
}

// The rings and glows at folded point f, each in its note's color, low notes
// red through to violet at the edge.
static float3 voice_light(float2 f, float k, constant DHVoiceLight* lights) {
  float3 light = float3(0.0);
  for (int i = 0; i < DH_VOICE_LIGHTS; ++i) {
    const DHVoiceLight l = lights[i];
    const float3 tint = mix(float3(1.0), rainbow(0.8 * l.hue), 0.6);
    if (l.ringLight > 0.0) {
      const float x = (length(f - dihedral_fold(float2(l.ringX, l.ringY), k)) - l.ringRadius) /
                      kRingWidth;
      light += tint * (kRingBright * l.ringLight * exp(-x * x));
    }
    if (l.glowLight > 0.0) {
      const float2 g = f - dihedral_fold(float2(l.glowX, l.glowY), k);
      light += tint * (kGlowBright * l.glowLight * exp(-dot(g, g) / (kGlowReach * kGlowReach)));
    }
  }
  return light;
}

static float2 rotate(float2 q, float angle) {
  const float2x2 rot = float2x2(float2(cos(angle), sin(angle)), float2(-sin(angle), cos(angle)));
  return rot * q;
}

static float3 palette(float t) {
  const float3 a = float3(0.5);
  const float3 b = float3(0.45);
  const float3 c = float3(1.0);
  const float3 d = float3(0.00, 0.33, 0.67);
  return a + b * cos(6.28318530718 * (c * t + d));
}

// Drifting stained glass at folded point f.
static float3 glass(float2 f, constant DHUniforms& u) {
  const float time = u.time;

  // Small hinge nudges inside a detent turn and zoom the glass.
  const float2 q = rotate(f, 0.03 * time + 0.5 * u.fine) * (1.25 + 0.2 * u.fine);

  // Flowing base layer: domain-warped interference that fills the screen.
  const float wx = q.x + 0.35 * sin(q.y * 2.1 + time * 0.11);
  const float wy = q.y + 0.35 * sin(q.x * 1.7 - time * 0.09);
  const float v = sin(wx * 3.1 + time * 0.07) + sin(wy * 2.7 - time * 0.05) +
                  sin((wx + wy) * 2.2 + time * 0.04);

  // Stained glass: bright panes with dark leading. Color steps hide under the leading.
  const float bands = v * 1.4;
  const float cell = abs(fract(bands) - 0.5) * 2.0;
  const float leading = smoothstep(0.08, 0.33, cell);
  const float pane = floor(bands + 0.5);

  // Drifting gems.
  float glow = 0.0;
  for (int i = 0; i < 5; ++i) {
    const float fi = float(i);
    const float2 c = float2(sin(time * 0.071 * (fi + 1.3) + fi * 1.7),
                            cos(time * 0.053 * (fi + 0.7) + fi * 2.3)) * (0.3 + 0.15 * fi);
    const float2 dq = q - c;
    glow += 0.006 / (0.003 + dot(dq, dq));
  }

  const float r = length(q);
  // Each detent gets its own color mood through the 0.09 * k term.
  const float t = 0.11 * pane + 0.05 * v + 0.15 * r + 0.015 * time + 0.09 * u.k + 0.08 * u.fine;
  const float3 col = palette(t);
  const float light = (0.25 + 0.75 * leading) * (0.75 + 0.25 * cos(cell * 3.0));
  return col * light + (1.0 - exp(-0.5 * glow)) * float3(1.0, 0.95, 0.85);
}

// Hammered bronze at folded point f, turned in rings like a bell's mouth,
// with patina and a slow sheen. The rings scallop once a wedge, so the fold
// shows: 2k lobes.
static float3 bells(float2 f, float k, constant DHUniforms& u) {
  const float time = u.time;
  const float2 q = rotate(f, 0.02 * time + 0.5 * u.fine) * (1.25 + 0.2 * u.fine);
  const float r = length(q);

  // Hammer marks: small dents across the metal.
  const float dent = sin(q.x * 17.0 + sin(q.y * 5.0)) * sin(q.y * 19.0 + sin(q.x * 4.0));
  // Turned rings with dark grooves between them.
  const float scallop = cos(2.0 * k * atan2(f.y, f.x)) * smoothstep(0.0, 0.4, r);
  const float rings = r * 7.0 + 0.12 * dent + 0.3 * scallop;
  const float band = fract(rings);
  const float groove = smoothstep(0.0, 0.12, band) * (1.0 - smoothstep(0.88, 1.0, band));

  const float t = 0.07 * floor(rings) + 0.06 * dent + 0.09 * u.k + 0.05 * u.fine + 0.01 * time;
  float3 col = float3(0.55, 0.40, 0.22) + float3(0.35, 0.28, 0.18) * cos(6.28318530718 * (t + float3(0.0, 0.08, 0.2)));
  const float patina = smoothstep(0.6, 1.4, sin(q.x * 3.1 + time * 0.03) + sin(q.y * 2.3 - time * 0.02) + 0.5 * dent);
  col = mix(col, float3(0.22, 0.52, 0.47), 0.55 * patina);

  const float sheen = pow(0.5 + 0.5 * cos(2.0 * atan2(q.y, q.x) + 2.0 * r - 0.05 * time), 8.0);
  const float light = (0.3 + 0.7 * groove) * (0.8 + 0.2 * dent);
  return col * light + 0.35 * sheen * groove * float3(1.0, 0.92, 0.75);
}

// Threads on a loom at folded point f: two crossing sets of strings, swaying
// slowly, over a dark ground. The mirrors weave them into a web.
static float3 strings(float2 f, constant DHUniforms& u) {
  const float time = u.time;
  const float2 q = rotate(f, 0.015 * time + 0.5 * u.fine) * (1.25 + 0.2 * u.fine);
  float3 col = float3(0.035, 0.03, 0.09);
  for (int set = 0; set < 2; ++set) {
    const float angle = set == 0 ? 0.35 : 1.25;
    const float2 along = float2(cos(angle), sin(angle));
    const float2 across = float2(-along.y, along.x);
    const float spacing = set == 0 ? 0.075 : 0.11;
    const float a = dot(q, along);
    // Each string sways on its own, as if it had just been played.
    const float c = dot(q, across) / spacing;
    const float index = floor(c + 0.5);
    const float sway = 0.12 * sin(a * 3.0 + time * (0.3 + 0.05 * index) + index * 1.7);
    const float x = c + sway - index;
    const float strand = exp(-x * x / 0.012);
    const float t = 0.05 * index + 0.3 * float(set) + 0.09 * u.k + 0.05 * u.fine + 0.01 * time;
    const float3 hue = float3(0.62, 0.45, 0.42) + float3(0.38, 0.32, 0.28) * cos(6.28318530718 * (t + float3(0.0, 0.12, 0.3)));
    col += hue * strand * (0.75 + 0.25 * sin(a * 9.0 + index));
  }
  return col;
}

// The instruments' looks at folded point f, mixed by how far the switch has
// crossed over. k is the fold's.
static float3 looks(float2 f, float k, constant DHUniforms& u) {
  float3 col = float3(0.0);
  if (u.lookGlass > 1e-3) col += u.lookGlass * glass(f, u);
  if (u.lookBells > 1e-3) col += u.lookBells * bells(f, k, u);
  if (u.lookStrings > 1e-3) col += u.lookStrings * strings(f, u);
  return col;
}

// The camera at folded point f. Hinge nudges turn and zoom it like the
// glass, but it doesn't drift, so the scene holds still until the phone moves.
static float3 camera_view(float2 f, float k, constant DHUniforms& u, texture2d<float> camera) {
  // The fold's wedge spans angles 0 to pi/k. Turn it to face the camera's
  // right, so at k = 1 the screen's right half shows the camera's right half
  // as it is and the left half mirrors it.
  float2 q = rotate(f, 0.5 * u.fine - 0.5 * M_PI_F / k) * (1.25 + 0.2 * u.fine);

  // Level the image: turning it clockwise by sourceAngle on screen means
  // sampling counterclockwise.
  q = rotate(q, u.sourceAngle) * kCameraScale;

  const float2 size = float2(camera.get_width(), camera.get_height());
  const float2 uv = 0.5 + 0.5 * float2(q.x, -q.y) * min(size.x, size.y) / size;
  // Past the image's edges, further mirrors.
  constexpr sampler s(filter::linear, address::mirrored_repeat);
  return camera.sample(s, uv).rgb;
}

fragment float4 dh_fragment(VertexOut in [[stage_in]],
                            constant DHUniforms& u [[buffer(0)]],
                            constant DHVoiceLight* lights [[buffer(1)]],
                            texture2d<float> camera [[texture(0), function_constant(kCamera)]]) {
  const float2 res = float2(u.resolutionX, u.resolutionY);
  const float s = 0.5 * min(res.x, res.y);
  float2 p = (in.position.xy - 0.5 * res) / s;
  p.y = -p.y;

  const float k = max(u.foldK, 1.0);
  const float2 f = dihedral_fold(p, k);
  const float2 g = ring_bend(wake(f, k, u), k, lights);

  float3 col = float3(0.0);
  if (!kCamera || u.sourceMix < 1.0) col = looks(g, k, u);
  if (kCamera) col = mix(col, camera_view(g, k, u, camera), smoothstep(0.0, 1.0, u.sourceMix));
  col += voice_light(f, k, lights);

  col *= 1.0 - 0.35 * clamp(length(p) - 0.6, 0.0, 1.0);
  return float4(saturate(col), 1.0);
}
