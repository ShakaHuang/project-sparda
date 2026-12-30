// Snapdragon Game Super Resolution 1 (mobile, green-channel edge upscale).
// Copyright (c) 2025, Qualcomm Innovation Center, Inc. SPDX-License-Identifier: BSD-3-Clause
// Adapted to texel coordinates and texelFetch (textureGather is unavailable with this sampler).
vec3 sgsrFetch(ivec2 p, ivec2 lo, ivec2 hi) { return texelFetch(s_image, clamp(p, lo, hi), 0).rgb; }

// textureGather order for the 2x2 block at b: (0,1) (1,1) (1,0) (0,0), green channel.
vec4 sgsrGather(ivec2 b, ivec2 lo, ivec2 hi) {
  return vec4(sgsrFetch(b + ivec2(0, 1), lo, hi).g, sgsrFetch(b + ivec2(1, 1), lo, hi).g,
              sgsrFetch(b + ivec2(1, 0), lo, hi).g, sgsrFetch(b, lo, hi).g);
}

vec2 sgsrWeight(float dx, float dy, float c, float stdv) {
  float x = (dx * dx + dy * dy) * 0.55 + clamp(abs(c) * stdv, 0.0, 1.0);
  float a = x - 4.0;
  float w = (x * a - a) * (a * a);
  return vec2(w, w * c);
}

// coord: source position in texels; lo..hi: the source rectangle.
vec3 sgsr1(vec2 coord, ivec2 lo, ivec2 hi) {
  vec2 t = coord - 0.5;
  ivec2 i = ivec2(floor(t));
  vec2 f = fract(t);
  vec3 color = mix(mix(sgsrFetch(i, lo, hi), sgsrFetch(i + ivec2(1, 0), lo, hi), f.x),
                   mix(sgsrFetch(i + ivec2(0, 1), lo, hi), sgsrFetch(i + ivec2(1, 1), lo, hi), f.x), f.y);

  vec2 img = coord + vec2(-0.5, 0.5);
  ivec2 p = ivec2(floor(img));
  vec2 pl = img - floor(img);
  vec4 left = sgsrGather(p - 1, lo, hi);
  float edge = abs(left.z - left.y) + abs(color.g - left.y) + abs(color.g - left.z);
  if (edge <= 8.0 / 255.0)
    return color;

  vec4 right = sgsrGather(p + ivec2(1, -1), lo, hi);
  vec4 upDown;
  upDown.xy = sgsrGather(p + ivec2(0, -2), lo, hi).wz;
  upDown.zw = sgsrGather(p, lo, hi).yx;

  float mean = (left.y + left.z + right.x + right.w) * 0.25;
  left -= mean;
  right -= mean;
  upDown -= mean;
  float center = color.g - mean;

  float sum = dot(abs(left), vec4(1.0)) + dot(abs(right), vec4(1.0)) + dot(abs(upDown), vec4(1.0));
  float stdv = 2.181818 / max(sum, 1.0e-5);

  vec2 a = sgsrWeight(pl.x, pl.y + 1.0, upDown.x, stdv);
  a += sgsrWeight(pl.x - 1.0, pl.y + 1.0, upDown.y, stdv);
  a += sgsrWeight(pl.x - 1.0, pl.y - 2.0, upDown.z, stdv);
  a += sgsrWeight(pl.x, pl.y - 2.0, upDown.w, stdv);
  a += sgsrWeight(pl.x + 1.0, pl.y - 1.0, left.x, stdv);
  a += sgsrWeight(pl.x, pl.y - 1.0, left.y, stdv);
  a += sgsrWeight(pl.x, pl.y, left.z, stdv);
  a += sgsrWeight(pl.x + 1.0, pl.y, left.w, stdv);
  a += sgsrWeight(pl.x - 1.0, pl.y - 1.0, right.x, stdv);
  a += sgsrWeight(pl.x - 2.0, pl.y - 1.0, right.y, stdv);
  a += sgsrWeight(pl.x - 2.0, pl.y, right.z, stdv);
  a += sgsrWeight(pl.x - 1.0, pl.y, right.w, stdv);

  float maxY = max(max(left.y, left.z), max(right.x, right.w));
  float minY = min(min(left.y, left.z), min(right.x, right.w));
  float y = clamp(2.0 * a.y / a.x, minY, maxY);
  float delta = clamp(y - center, -23.0 / 255.0, 23.0 / 255.0);
  return clamp(color + delta, 0.0, 1.0);
}
