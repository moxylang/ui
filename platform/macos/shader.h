#define MX_SHADER(...) #__VA_ARGS__

static const char *mx_shader = "#include <metal_stdlib>\n" MX_SHADER(
using namespace metal;

struct Instance {
  float4 rect, clip, first, second, stroke, params, uv;
  uint4 links;
};

struct Vertex {
  float4 position [[position]];
  float2 point;
  float2 unit;
  uint index [[flat]];
};

vertex Vertex mx_vertex(uint vertex_id [[vertex_id]], uint instance_id [[instance_id]],
                        const device Instance *items [[buffer(0)]],
                        constant float2 &viewport [[buffer(1)]]) {
  const float2 corners[] = {
    float2(0, 0), float2(1, 0), float2(0, 1),
    float2(0, 1), float2(1, 0), float2(1, 1)
  };
  float2 unit = corners[vertex_id];
  const device Instance &item = items[instance_id];
  float4 rect = item.rect;
  float2 point = rect.xy + unit * rect.zw;
  if (item.params.w == 3 && item.params.x == 1) {
    point = mix(item.clip.xy, item.clip.zw, unit);
    unit = (point - rect.xy) / rect.zw;
  } else if ((item.params.w == 4 || item.params.w == 6) && item.params.z == 1) {
    float2 d = (unit - 0.5) * rect.zw;
    point = rect.xy + rect.zw * 0.5 + d.x * item.second.xy + d.y * item.second.zw + item.stroke.xy;
  }
  return {float4(point / viewport * float2(2, -2) + float2(-1, 1), 0, 1),
          point, unit, instance_id};
}

float rounded_distance(float2 point, float2 half_size, float radius) {
  float2 q = abs(point) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

uint quad_corner(float2 at) {
  if (at.y < 0) return at.x < 0 ? 0 : 1;
  return at.x < 0 ? 3 : 2;
}

float2 shadow_erf(float2 x) {
  float2 t = 1.0 / (1.0 + 0.3275911 * abs(x));
  float2 tail = ((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t
    - 0.284496736) * t + 0.254829592) * t * exp(-x * x);
  return sign(x) * (1.0 - tail);
}

float4 box_shadow_color(const device Instance &item, const device float4 *edges, float2 point, float aa) {
  float4 shape = item.second;
  float coverage = 0;
  if (all(shape.zw > 0)) {
    float2 local = point - shape.xy - shape.zw * 0.5;
    uint corner = quad_corner(local);
    if (item.params.z == 2 || item.params.y <= 0) {
      float distance = rounded_distance(local, shape.zw * 0.5, item.uv[corner]);
      coverage = item.params.z == 2 ? 1 - smoothstep(-0.22 * item.params.y, item.params.y, distance)
        : saturate(0.5 - distance / (2 * aa));
    } else {
      uint index = item.links.y;
      float4 geometry = edges[index];
      float radius = edges[index + 1][corner];
      float power = edges[index + 2][corner];
      float2 q = abs(local) - geometry.xy + radius;
      float2 positive = max(q, 0.0);
      float high = max(positive.x, positive.y);
      float ratio = min(positive.x, positive.y) / max(high, 0.000001);
      float distance = high * pow(1 + pow(ratio, power), 1 / power) + min(max(q.x, q.y), 0.0) - radius;
      float2 integral = shadow_erf(float2(distance + geometry.w, distance) * geometry.z);
      coverage = saturate((integral.x - integral.y) * edges[index + 3][corner]);
    }
  }
  if (item.params.z == 1) {
    float4 mask = edges[item.links.x];
    float2 local = point - mask.xy - mask.zw * 0.5;
    float distance = rounded_distance(local, mask.zw * 0.5, item.stroke[quad_corner(local)]);
    coverage = (1 - coverage) * saturate(0.5 - distance / (2 * aa));
  }
  float alpha = item.first.a * coverage;
  return float4(item.first.rgb * alpha, alpha);
}

float2 path_field(float2 point, const device float4 *edges, uint4 links, float reach) {
  int winding = as_type<int>(links.w);
  float distance = reach * reach;
  for (uint i = 0; i < links.y; i++) {
    float4 edge = edges[links.x + i];
    float2 from = edge.xy;
    float2 to = edge.zw;
    float2 vector = to - from;
    float t = clamp(dot(point - from, vector) / max(dot(vector, vector), 0.000001), 0.0, 1.0);
    float2 near = point - (from + vector * t);
    distance = min(distance, dot(near, near));
    bool upward = from.y <= point.y && to.y > point.y;
    bool downward = to.y <= point.y && from.y > point.y;
    float cross = vector.x * (point.y - from.y) - vector.y * (point.x - from.x);
    if (upward && cross > 0) winding++;
    if (downward && cross < 0) winding--;
  }
  bool inside = (links.z & 1) != 0 ? (abs(winding) % 2) != 0 : winding != 0;
  return float2(sqrt(distance) * (inside ? -1.0 : 1.0), sqrt(distance));
}

float path_sample_coverage(float2 at, const device float4 *edges, uint4 links, float aa) {
  float4 x = at.x + float4(-0.75, -0.25, 0.25, 0.75) * aa;
  float4 y = at.y + float4(0.25, -0.75, 0.75, -0.25) * aa;
  int4 winding = as_type<int>(links.w);
  for (uint i = 0; i < links.y; i++) {
    float4 edge = edges[links.x + i];
    float2 vector = edge.zw - edge.xy;
    int direction = vector.y > 0 ? 1 : -1;
    float4 side = (vector.x * (y - edge.y) - vector.y * (x - edge.x)) * float(direction);
    int4 above = select(int4(0), int4(1), y >= min(edge.y, edge.w));
    int4 below = select(int4(0), int4(1), y < max(edge.y, edge.w));
    winding += above * below * select(int4(0), int4(direction), side > 0);
  }
  if ((links.z & 1) != 0) winding = abs(winding) % 2;
  return dot(select(float4(0), float4(0.25), winding != 0), float4(1));
}

float3 linear_srgb_to_p3(float3 rgb) {
  return float3(
    dot(rgb, float3(0.82246197, 0.17753803, 0.0)),
    dot(rgb, float3(0.03319420, 0.96680580, 0.0)),
    dot(rgb, float3(0.01708263, 0.07239744, 0.91051993)));
}

float3 rgb_transfer(float3 linear) {
  linear = saturate(linear);
  return select(1.055 * pow(linear, float3(1.0 / 2.4)) - 0.055,
    linear * 12.92, linear <= 0.0031308);
}

float3 srgb_to_p3(float3 rgb) {
  rgb = saturate(rgb);
  float3 linear = select(pow((rgb + 0.055) / 1.055, float3(2.4)),
    rgb / 12.92, rgb <= 0.04045);
  return rgb_transfer(linear_srgb_to_p3(linear));
}

float4 texture_in_gamut(float4 premultiplied, bool display_p3) {
  if (!display_p3 || premultiplied.a <= 0.0) return premultiplied;
  return float4(srgb_to_p3(premultiplied.rgb / premultiplied.a) * premultiplied.a,
    premultiplied.a);
}

float3 oklab_rgb(float3 lab, bool display_p3) {
  float3 roots = lab.x + lab.y * float3(0.3963377774, -0.1055613458, -0.0894841775)
    + lab.z * float3(0.2158037573, -0.0638541728, -1.2914855480);
  float3 lms = roots * roots * roots;
  float3 linear = float3(
    dot(lms, float3(4.0767416621, -3.3077115913, 0.2309699292)),
    dot(lms, float3(-1.2684380046, 2.6097574011, -0.3413193965)),
    dot(lms, float3(-0.0041960863, -0.7034186147, 1.7076147010)));
  return rgb_transfer(display_p3 ? linear_srgb_to_p3(linear) : linear);
}

float4 shape_fill(const device Instance &item, float2 unit, float aa, bool display_p3) {
  float mode = item.params.z;
  if (mode < 2) return mix(item.first, item.second, mode == 1 ? unit.x : unit.y);

  float2 local = unit * item.rect.zw;
  if (mode <= 3) {
    float at = 0.5 + dot(local - item.rect.zw * 0.5, item.uv.xy);
    float span = item.uv.w - item.uv.z;
    float t = span > 0 ? saturate((at - item.uv.z) / span) : step(item.uv.z, at);
    float4 color = mix(item.first, item.second, t);
    if (mode == 3) color.rgb = oklab_rgb(color.rgb, display_p3);
    return color;
  }

  if (item.params.w == 3) local -= item.params.y + 1;
  float4 color = item.first;
  if (mode == 4) {
    float at = (local.x + local.y) * 0.7071067812;
    float distance = abs((fract(at / item.uv.y + 0.5) - 0.5) * item.uv.y);
    float coverage = saturate((item.uv.x * 0.5 - distance + aa) / (2 * aa));
    color.a *= item.uv.y <= 2 * aa ? item.uv.x / item.uv.y : coverage;
  } else {
    float2 cell = floor(local / item.uv.x);
    float sum = cell.x + cell.y;
    color.a *= item.uv.x <= 2 * aa ? 0.5 : sum - 2 * floor(sum * 0.5);
  }
  return color;
}

float dash_alpha(float at, float period, float dash, float aa) {
  if (period <= 2 * aa) return saturate(dash / period);
  float offset = abs((fract((at - dash * 0.5) / period + 0.5) - 0.5) * period);
  return saturate(0.5 + (dash * 0.5 - offset) / (2 * aa));
}

uint nearest_border(float2 point, float2 size, float4 widths) {
  float4 distance = float4(point.y, size.x - point.x, size.y - point.y, point.x);
  float4 score = select(float4(1.0e20), distance / max(widths, float4(0.0001)), widths > 0);
  uint horizontal = score.z < score.x ? 2 : 0;
  uint vertical = score.w < score.y ? 3 : 1;
  return score[vertical] < score[horizontal] ? vertical : horizontal;
}

float quad_dash(float2 point, float2 size, float4 radii, float4 widths,
                uint corner, float2 mirrored, float aa) {
  float4 straight = float4(size.x, size.y, size.x, size.y) - radii - radii.yzwx;
  float4 along = float4(point.x, point.y, size.x - point.x, size.y - point.y) - radii;
  uint side = nearest_border(point, size, widths);
  if (all(radii == 0)) {
    float width = widths[side];
    if (width <= 0) return 1;
    float dash = 2 * width;
    float available = straight[side] - dash;
    float period = available / max(1.0, floor(available / (3 * width)));
    if (period <= dash) return 1;
    return dash_alpha(along[side], period, dash, aa);
  }

  // express each straight side and following arc in periods of its own width
  float4 speeds = select(float4(0), 1.0 / (3 * max(widths, float4(0.0001))), widths > 0);
  float4 next = speeds.yzwx;
  float4 arc_speeds = select(max(speeds, next), min(speeds, next), min(speeds, next) > 0);
  const float half_pi = 1.57079632679;
  float4 end_side = straight * speeds;
  float4 segments = end_side + half_pi * radii.yzwx * arc_speeds;
  float4 starts = float4(0, segments.x, segments.x + segments.y,
    segments.x + segments.y + segments.z);
  float total = starts.w + segments.w;
  if (total < 1) return 1;
  float speed = speeds[side];
  float at = starts[side] + clamp(along[side], 0.0, straight[side]) * speed;
  if (all(mirrored > 0)) {
    uint arc = (corner + 3) % 4;
    float angle = atan2(mirrored.y, mirrored.x);
    float clockwise = arc % 2 == 0 ? half_pi - angle : angle;
    speed = arc_speeds[arc];
    at = starts[arc] + end_side[arc] + clockwise * radii[corner] * speed;
  }
  if (speed <= 0) return 1;
  return dash_alpha(at, total / floor(total), 2.0 / 3.0, aa * speed);
}

float4 outline_color(const device Instance &item, const device float4 *edges, float2 unit,
                     float aa, bool display_p3) {
  float4 radii = edges[item.links.x];
  float4 widths = edges[item.links.x + 1];
  float2 size = item.rect.zw;
  float2 point = unit * size;
  float2 local = point - size * 0.5;
  uint corner = quad_corner(local);
  float radius = radii[corner];
  float outer = rounded_distance(local, size * 0.5, radius);
  float coverage = 1.0 - smoothstep(-aa, aa, outer);
  float4 base = shape_fill(item, unit, aa, display_p3);
  float4 base_color = float4(base.rgb * base.a, base.a);
  if (coverage <= 0 || item.stroke.a <= 0 || all(widths <= 0)) return base_color * coverage;

  float2 low = widths.wx;
  float2 high = size - widths.yz;
  float2 mirrored = abs(local) - size * 0.5 + radius;
  float inner = 0;
  if (all(high > low)) {
    float2 sides = max(low - point, point - high);
    float distance = max(sides.x, sides.y);
    float2 adjacent = select(widths.wx, widths.yz, local >= 0);
    float2 ellipse = radius - adjacent;
    if (all(mirrored > 0) && all(ellipse > 0)) {
      if (adjacent.x == adjacent.y) {
        distance = max(distance, outer + adjacent.x);
      } else {
        float2 q = mirrored / ellipse;
        float curve = (dot(q, q) - 1.0) / max(2.0 * length(q / ellipse), 0.0001);
        distance = max(distance, curve);
      }
    }
    inner = 1.0 - smoothstep(-aa, aa, distance);
  }
  float ring = saturate(1.0 - inner / coverage);
  if (ring <= 0) return base_color * coverage;
  if (item.links.y != 0) ring *= quad_dash(point, size, radii, widths, corner, mirrored, aa);
  float alpha = item.stroke.a * ring;
  return (base_color * (1.0 - alpha) + float4(item.stroke.rgb * alpha, alpha)) * coverage;
}

fragment float4 mx_fragment(Vertex in [[stage_in]], const device Instance *items [[buffer(0)]],
                            const device float4 *edges [[buffer(1)]],
                            constant uint &color_gamut [[buffer(2)]],
                            texture2d<float> atlas [[texture(0)]],
                            texture2d<float> chroma [[texture(1)]]) {
  const device Instance &item = items[in.index];
  bool display_p3 = color_gamut != 0;
  const bool tiled = item.params.w == 3 && item.params.x == 1;
  if (!tiled && (any(in.point < item.clip.xy) || any(in.point >= item.clip.xy + item.clip.zw)))
    discard_fragment();

  float pixel = max(0.5 * max(length(dfdx(in.point)), length(dfdy(in.point))), 0.001);
  if (item.params.w == 8) return outline_color(item, edges, in.unit, pixel, display_p3);
  if (item.params.w == 11) return box_shadow_color(item, edges, in.point, pixel);
  float4 color = item.first;
  if (item.params.w == 10) {
    float thickness = item.params.y;
    float2 wave = (in.unit - float2(0.0, 0.5)) * item.rect.zw;
    float frequency = 6.2831853 / (9.0 * thickness);
    float amplitude = 0.8 * thickness;
    float phase = wave.x * frequency;
    float slope = amplitude * frequency * cos(phase);
    float distance = abs(wave.y - amplitude * sin(phase)) * rsqrt(1.0 + slope * slope);
    color.a *= saturate(0.5 + (0.5 * thickness - distance) / (2.0 * pixel));
  } else if (item.params.w == 1) {
    constexpr sampler filter(coord::normalized, filter::linear, address::clamp_to_edge);
    float2 uv = item.uv.xy + in.unit * item.uv.zw;
    color.a *= atlas.sample(filter, uv).r;
  } else if (item.params.w == 5) {
    constexpr sampler filter(coord::normalized, filter::linear, address::clamp_to_edge);
    return texture_in_gamut(atlas.sample(filter, item.uv.xy + in.unit * item.uv.zw), display_p3) * color.a;
  } else if (item.params.w == 3) {
    float aa = pixel;
    float2 field = path_field(in.point, edges, item.links, item.params.y + aa + 1);
    float fill = 1.0 - smoothstep(-aa, aa, field.x);
    if ((item.links.z & 2) != 0 && field.y < aa) {
      fill = path_sample_coverage(in.point, edges, item.links, aa);
    }
    float stroke = item.params.y > 0 ? 1.0 - smoothstep(-aa, aa, field.y - item.params.y) : 0;
    float4 base = shape_fill(item, in.unit, pixel, display_p3);
    base.a *= fill;
    float4 line = item.stroke;
    line.a *= stroke;
    return float4(line.rgb * line.a + base.rgb * base.a * (1.0 - line.a),
                  line.a + base.a * (1.0 - line.a));
  } else {
    bool sprite = item.params.w == 4 || item.params.w == 6;
    float2 half_size = item.rect.zw / 2.0;
    float2 local = (in.unit - 0.5) * item.rect.zw;
    float radius = item.params.x;
    float4 radii = as_type<float4>(item.links);
    if (sprite && any(radii > 0)) radius = radii[quad_corner(local)];
    float distance = rounded_distance(local, half_size, clamp(radius, 0.0, min(half_size.x, half_size.y)));
    float aa = max(fwidth(distance) * 0.5, 0.001);
    float coverage = 1.0 - smoothstep(-aa, aa, distance);
    if (item.params.w == 7) {
      constexpr sampler filter(coord::normalized, filter::linear, address::clamp_to_edge);
      float2 uv = item.uv.xy + in.unit * item.uv.zw;
      float y = (atlas.sample(filter, uv).r - item.second.x) * item.second.y;
      float2 cbcr = (chroma.sample(filter, uv).rg - 128.0 / 255.0) * item.second.z;
      float3 rgb = y + float3(cbcr.y * item.stroke.x,
        dot(cbcr, item.stroke.yz), cbcr.x * item.stroke.w);
      float alpha = color.a * coverage;
      return float4((display_p3 ? srgb_to_p3(rgb) : saturate(rgb)) * alpha, alpha);
    }
    if (sprite) {
      constexpr sampler filter(coord::normalized, filter::linear, address::clamp_to_edge);
      float4 pixel = atlas.sample(filter, item.uv.xy + in.unit * item.uv.zw);
      if (item.params.w == 6) pixel.rgb = color.rgb * pixel.a;
      if (item.params.y != 0) pixel.rgb = dot(pixel.rgb, float3(0.2126, 0.7152, 0.0722));
      else if (item.params.w != 6) pixel = texture_in_gamut(pixel, display_p3);
      return pixel * (color.a * coverage);
    }
    color = shape_fill(item, in.unit, pixel, display_p3);
    if (item.params.y > 0) {
      float inner = 1.0 - smoothstep(-aa, aa, distance + item.params.y);
      color = mix(item.stroke, color, inner);
    }
    color.a *= coverage;
  }
  return float4(color.rgb * color.a, color.a);
}
);

#undef MX_SHADER
