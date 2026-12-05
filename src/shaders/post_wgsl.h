#pragma once
// Screen-space post-processing for the 3D frame (render/post_fx.h). A port rule (tier 6),
// not recovered behaviour: the original draws its scene straight to the backbuffer and has
// no post pass. Embedded for the same reason as the model shader: the web build has no
// filesystem to load a .wgsl from.
//
// Three fragment entry points share one full-screen triangle:
//   fs_down       dual-filter (Kawase) downsample, 5 taps, into the next blur level
//   fs_up         dual-filter upsample, 8 taps; the pipeline blends it over the level
//                 below with the blend constant, so every level stays a normalised blur
//   fs_composite  scene + blur + depth -> the target: background softening, depth
//                 outline, diffusion glow, grade, vignette
//
// Depth arrives as the raw Depth24 value of a perspectiveLH_ZO projection. With the far
// plane far beyond the near one, 1/(1-d) is proportional to view z, so a ratio of two such
// values is a ratio of distances and needs neither clip plane — every camera in the game
// (arena presets, stage/title cameras) gets the same test without passing its planes.
namespace shaders {

inline constexpr const char* kPostWGSL = R"WGSL(
struct VsOut {
  @builtin(position) pos : vec4f,
  @location(0) uv : vec2f,
};

@vertex fn vs_full(@builtin(vertex_index) i : u32) -> VsOut {
  let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
  var o : VsOut;
  o.pos = vec4f(p * 2.0 - 1.0, 0.0, 1.0);
  o.uv = vec2f(p.x, 1.0 - p.y);
  return o;
}

@group(0) @binding(0) var blurSrc : texture_2d<f32>;
@group(0) @binding(1) var blurSamp : sampler;

@fragment fn fs_down(in : VsOut) -> @location(0) vec4f {
  let t = 1.0 / vec2f(textureDimensions(blurSrc));
  var c = textureSampleLevel(blurSrc, blurSamp, in.uv, 0.0) * 4.0;
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f(-1.0, -1.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 1.0, -1.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f(-1.0,  1.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 1.0,  1.0), 0.0);
  return vec4f(c.rgb / 8.0, 1.0);
}

@fragment fn fs_up(in : VsOut) -> @location(0) vec4f {
  let t = 1.0 / vec2f(textureDimensions(blurSrc));
  var c = vec4f(0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f(-2.0,  0.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 2.0,  0.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 0.0, -2.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 0.0,  2.0), 0.0);
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f(-1.0, -1.0), 0.0) * 2.0;
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 1.0, -1.0), 0.0) * 2.0;
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f(-1.0,  1.0), 0.0) * 2.0;
  c += textureSampleLevel(blurSrc, blurSamp, in.uv + t * vec2f( 1.0,  1.0), 0.0) * 2.0;
  return vec4f(c.rgb / 12.0, 1.0);
}

struct Post {
  glow    : vec4f,   // x strength, y threshold, z clarity, w exposure
  outline : vec4f,   // x strength, y width (px), z ratio where it starts, w where it is full
  dof     : vec4f,   // x strength, y start (x focus), z full (x focus), w outline fade (x focus)
  grade   : vec4f,   // x vibrance, y contrast, z split-tone, w vignette
  shadowTint : vec4f,
  highTint   : vec4f,
  ink        : vec4f,   // rgb line colour as a multiple of the pixel's own colour
  haze       : vec4f,   // rgb aerial-perspective colour, a its strength
  focus      : vec4f,   // x the fighters' farthest 1/(1-d), 0 = find it in the frame
};

@group(0) @binding(0) var sceneTex : texture_2d<f32>;
@group(0) @binding(1) var blurTex : texture_2d<f32>;
@group(0) @binding(2) var depthTex : texture_depth_2d;
@group(0) @binding(3) var postSamp : sampler;
@group(0) @binding(4) var<uniform> P : Post;

fn luma(c : vec3f) -> f32 { return dot(c, vec3f(0.299, 0.587, 0.114)); }

fn viewZ(px : vec2i) -> f32 {
  let dims = vec2i(textureDimensions(depthTex));
  let d = textureLoad(depthTex, clamp(px, vec2i(0), dims - 1), 0);
  return 1.0 / max(1.0 - d, 1e-7);
}

@fragment fn fs_composite(in : VsOut) -> @location(0) vec4f {
  let dims = vec2f(textureDimensions(depthTex));
  let px = vec2i(in.pos.xy);
  var c = textureSampleLevel(sceneTex, postSamp, in.uv, 0.0).rgb;
  let blur = textureSampleLevel(blurTex, postSamp, in.uv, 0.0).rgb;
  let zc = viewZ(px);
  let sky = textureLoad(depthTex, px, 0) >= 1.0;

  // Focus: the farthest fighter, projected by the renderer, so everyone in the fight
  // stays sharp and only the set behind them softens. Without fighters, the nearest
  // surface on a grid over the middle of the frame stands in.
  var zf = P.focus.x;
  if (zf <= 0.0) {
    zf = 1e30;
    for (var j = 0; j < 3; j++) {
      for (var i = 0; i < 5; i++) {
        let q = dims * vec2f(0.30 + 0.10 * f32(i), 0.35 + 0.15 * f32(j));
        zf = min(zf, viewZ(vec2i(q)));
      }
    }
  }

  // Background softening: the stage behind the focus distance takes the blur, so the
  // fighters read as the sharp layer over a painted backdrop.
  var far = smoothstep(zf * P.dof.y, zf * P.dof.z, zc);
  if (sky) { far = 1.0; }
  let soft = far * P.dof.x;
  // Clarity: local contrast on the in-focus layer, against the same wide blur.
  c = c + (c - blur) * P.glow.z * (1.0 - soft);
  c = mix(c, blur, soft);
  // Aerial perspective: the softened stage also lifts toward a pale haze, the way
  // painted anime backdrops separate the cast from the set.
  c = mix(c, P.haze.rgb, far * P.haze.a);

  // Depth outline: a pixel whose neighbour is much farther sits on a silhouette edge of
  // the nearer surface, so the line is drawn on the near side and hugs the figure.
  // Width is given at 720 lines and scales with the frame, so a capture and a window
  // of another size draw the same line.
  let w = max(P.outline.y * dims.y / 720.0, 1.0);
  // Coverage rather than a max over the taps: the share of a ring at two radii that
  // falls off the edge, so a pixel the silhouette only grazes gets a partial line and
  // the outline is antialiased instead of stair-stepped.
  var cover = 0.0;
  let offs = array<vec2f, 8>(vec2f(1.0, 0.0), vec2f(-1.0, 0.0), vec2f(0.0, 1.0), vec2f(0.0, -1.0),
                             vec2f(0.7, 0.7), vec2f(-0.7, 0.7), vec2f(0.7, -0.7), vec2f(-0.7, -0.7));
  for (var k = 0; k < 8; k++) {
    for (var r = 0; r < 2; r++) {
      let zn = viewZ(px + vec2i(round(offs[k] * w * (0.5 + 0.5 * f32(r)))));
      cover += smoothstep(P.outline.z, P.outline.w, zn / zc - 1.0);
    }
  }
  var line = clamp(cover / 16.0 * 3.0, 0.0, 1.0) * P.outline.x;
  line *= 1.0 - smoothstep(zf * P.dof.w * 0.5, zf * P.dof.w, zc);
  if (sky) { line = 0.0; }
  c = mix(c, c * P.ink.rgb, line);

  // Diffusion glow: the bright part of the wide blur, screened over the frame.
  let g = blur * smoothstep(P.glow.y, 1.0, luma(blur)) * P.glow.x;
  c = 1.0 - (1.0 - clamp(c, vec3f(0.0), vec3f(1.0))) * (1.0 - clamp(g, vec3f(0.0), vec3f(1.0)));

  // Grade.
  c *= P.glow.w;
  c = mix(c, c * c * (3.0 - 2.0 * c), P.grade.y);
  let l = luma(c);
  let sat = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
  c = mix(vec3f(l), c, 1.0 + P.grade.x * (1.0 - sat));
  let lo = 1.0 - smoothstep(0.0, 0.5, l);
  let hi = smoothstep(0.5, 1.0, l);
  c *= mix(vec3f(1.0), P.shadowTint.rgb, lo * P.grade.z);
  c *= mix(vec3f(1.0), P.highTint.rgb, hi * P.grade.z);

  // Vignette, aspect-corrected so it is round on a wide frame.
  let v = (in.uv - 0.5) * vec2f(dims.x / dims.y, 1.0);
  c *= 1.0 - P.grade.w * smoothstep(0.35, 1.05, length(v));

  return vec4f(clamp(c, vec3f(0.0), vec3f(1.0)), 1.0);
}
)WGSL";

}  // namespace shaders
