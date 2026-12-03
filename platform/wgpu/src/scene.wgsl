struct Instance {
  rect: vec4<f32>,
  clip: vec4<f32>,
  first: vec4<f32>,
  second: vec4<f32>,
  stroke: vec4<f32>,
  params: vec4<f32>,
  uv: vec4<f32>,
  links: vec4<u32>,
}

struct Frame {
  extent: vec2<f32>,
}

struct Vertex {
  @builtin(position) position: vec4<f32>,
  @location(0) point: vec2<f32>,
  @location(1) unit: vec2<f32>,
  @location(2) @interpolate(flat) index: u32,
}

@group(0) @binding(0) var<storage, read> items: array<Instance>;
@group(0) @binding(1) var<storage, read> edges: array<vec4<f32>>;
@group(0) @binding(2) var<uniform> frame: Frame;
@group(1) @binding(0) var atlas: texture_2d<f32>;
@group(1) @binding(1) var atlas_sampler: sampler;

@vertex fn vertex(@builtin(vertex_index) vertex_index: u32,
                  @builtin(instance_index) index: u32) -> Vertex {
  const corners = array(
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),
    vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0)
  );
  var unit = corners[vertex_index];
  let item = items[index];
  let rect = item.rect;
  var point = rect.xy + unit * rect.zw;
  if item.params.w == 3.0 && item.params.x == 1.0 {
    point = mix(item.clip.xy, item.clip.zw, unit);
    unit = (point - rect.xy) / rect.zw;
  } else if (item.params.w == 4.0 || item.params.w == 6.0) && item.params.z == 1.0 {
    let d = (unit - 0.5) * rect.zw;
    point = rect.xy + rect.zw * 0.5 + d.x * item.second.xy + d.y * item.second.zw + item.stroke.xy;
  }
  let position = vec4(point / frame.extent * vec2(2.0, -2.0) + vec2(-1.0, 1.0), 0.0, 1.0);
  return Vertex(position, point, unit, index);
}

fn rounded_distance(at: vec2<f32>, half_size: vec2<f32>, radius: f32) -> f32 {
  let q = abs(at) - half_size + radius;
  return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - radius;
}

fn quad_corner(at: vec2<f32>) -> u32 {
  if at.y < 0.0 { return select(0u, 1u, at.x >= 0.0); }
  return select(3u, 2u, at.x >= 0.0);
}

fn shadow_erf(x: vec2<f32>) -> vec2<f32> {
  let t = 1.0 / (1.0 + 0.3275911 * abs(x));
  let tail = ((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t
    - 0.284496736) * t + 0.254829592) * t * exp(-x * x);
  return sign(x) * (1.0 - tail);
}

fn box_shadow_color(item: Instance, point: vec2<f32>, aa: f32) -> vec4<f32> {
  let shape = item.second;
  var coverage = 0.0;
  if all(shape.zw > vec2(0.0)) {
    let local = point - shape.xy - shape.zw * 0.5;
    let corner = quad_corner(local);
    if item.params.z == 2.0 || item.params.y <= 0.0 {
      let distance = rounded_distance(local, shape.zw * 0.5, item.uv[corner]);
      if item.params.z == 2.0 {
        coverage = 1.0 - smoothstep(-0.22 * item.params.y, item.params.y, distance);
      } else {
        coverage = clamp(0.5 - distance / (2.0 * aa), 0.0, 1.0);
      }
    } else {
      let index = item.links.y;
      let geometry = edges[index];
      let radius = edges[index + 1u][corner];
      let power = edges[index + 2u][corner];
      let q = abs(local) - geometry.xy + radius;
      let positive = max(q, vec2(0.0));
      let high = max(positive.x, positive.y);
      let ratio = min(positive.x, positive.y) / max(high, 0.000001);
      let distance = high * pow(1.0 + pow(ratio, power), 1.0 / power) + min(max(q.x, q.y), 0.0) - radius;
      let integral = shadow_erf(vec2(distance + geometry.w, distance) * geometry.z);
      coverage = clamp((integral.x - integral.y) * edges[index + 3u][corner], 0.0, 1.0);
    }
  }
  if item.params.z == 1.0 {
    let mask = edges[item.links.x];
    let local = point - mask.xy - mask.zw * 0.5;
    let distance = rounded_distance(local, mask.zw * 0.5, item.stroke[quad_corner(local)]);
    coverage = (1.0 - coverage) * clamp(0.5 - distance / (2.0 * aa), 0.0, 1.0);
  }
  let alpha = item.first.a * coverage;
  return vec4(item.first.rgb * alpha, alpha);
}

fn path_field(at: vec2<f32>, links: vec4<u32>, reach: f32) -> vec2<f32> {
  var winding = bitcast<i32>(links.w);
  var distance_squared = reach * reach;
  for (var i = 0u; i < links.y; i++) {
    let edge = edges[links.x + i];
    let edge_start = edge.xy;
    let edge_end = edge.zw;
    let vector = edge_end - edge_start;
    let t = clamp(dot(at - edge_start, vector) / max(dot(vector, vector), 0.000001), 0.0, 1.0);
    let offset = at - (edge_start + vector * t);
    distance_squared = min(distance_squared, dot(offset, offset));
    let upward = edge_start.y <= at.y && edge_end.y > at.y;
    let downward = edge_end.y <= at.y && edge_start.y > at.y;
    let cross = vector.x * (at.y - edge_start.y) - vector.y * (at.x - edge_start.x);
    if upward && cross > 0.0 { winding++; }
    if downward && cross < 0.0 { winding--; }
  }
  let inside = select(winding != 0, abs(winding) % 2 != 0, (links.z & 1u) != 0u);
  let d = sqrt(distance_squared);
  return vec2(select(d, -d, inside), d);
}

fn path_sample_coverage(at: vec2<f32>, links: vec4<u32>, aa: f32) -> f32 {
  let x = vec4(at.x) + vec4(-0.75, -0.25, 0.25, 0.75) * aa;
  let y = vec4(at.y) + vec4(0.25, -0.75, 0.75, -0.25) * aa;
  var winding = vec4(bitcast<i32>(links.w));
  for (var i = 0u; i < links.y; i++) {
    let edge = edges[links.x + i];
    let vector = edge.zw - edge.xy;
    let direction = select(-1, 1, vector.y > 0.0);
    let side = (vector.x * (y - edge.y) - vector.y * (x - edge.x)) * f32(direction);
    let above = select(vec4(0), vec4(1), y >= vec4(min(edge.y, edge.w)));
    let below = select(vec4(0), vec4(1), y < vec4(max(edge.y, edge.w)));
    winding += above * below * select(vec4(0), vec4(direction), side > vec4(0.0));
  }
  if (links.z & 1u) != 0u { winding = abs(winding) % vec4(2); }
  return dot(select(vec4(0.0), vec4(0.25), winding != vec4(0)), vec4(1.0));
}

fn oklab_srgb(lab: vec3<f32>) -> vec3<f32> {
  let roots = vec3(lab.x) + lab.y * vec3(0.3963377774, -0.1055613458, -0.0894841775)
    + lab.z * vec3(0.2158037573, -0.0638541728, -1.2914855480);
  let lms = roots * roots * roots;
  let linear = clamp(vec3(
    dot(lms, vec3(4.0767416621, -3.3077115913, 0.2309699292)),
    dot(lms, vec3(-1.2684380046, 2.6097574011, -0.3413193965)),
    dot(lms, vec3(-0.0041960863, -0.7034186147, 1.7076147010))
  ), vec3(0.0), vec3(1.0));
  return select(1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
    linear * 12.92, linear <= vec3(0.0031308));
}

fn shape_fill(item: Instance, unit: vec2<f32>, aa: f32) -> vec4<f32> {
  let mode = item.params.z;
  if mode < 2.0 {
    return mix(item.first, item.second, select(unit.y, unit.x, mode == 1.0));
  }
  var local = unit * item.rect.zw;
  if mode <= 3.0 {
    let at = 0.5 + dot(local - item.rect.zw * 0.5, item.uv.xy);
    let span = item.uv.w - item.uv.z;
    var t = step(item.uv.z, at);
    if span > 0.0 { t = clamp((at - item.uv.z) / span, 0.0, 1.0); }
    let color = mix(item.first, item.second, t);
    if mode == 3.0 { return vec4(oklab_srgb(color.rgb), color.a); }
    return color;
  }

  if item.params.w == 3.0 { local -= vec2(item.params.y + 1.0); }
  var color = item.first;
  if mode == 4.0 {
    let at = (local.x + local.y) * 0.7071067812;
    let distance = abs((fract(at / item.uv.y + 0.5) - 0.5) * item.uv.y);
    let coverage = clamp((item.uv.x * 0.5 - distance + aa) / (2.0 * aa), 0.0, 1.0);
    color.a *= select(coverage, item.uv.x / item.uv.y, item.uv.y <= 2.0 * aa);
  } else {
    let cell = floor(local / item.uv.x);
    let sum = cell.x + cell.y;
    color.a *= select(sum - 2.0 * floor(sum * 0.5), 0.5, item.uv.x <= 2.0 * aa);
  }
  return color;
}

fn dash_alpha(at: f32, period: f32, dash: f32, aa: f32) -> f32 {
  if period <= 2.0 * aa { return clamp(dash / period, 0.0, 1.0); }
  let offset = abs((fract((at - dash * 0.5) / period + 0.5) - 0.5) * period);
  return clamp(0.5 + (dash * 0.5 - offset) / (2.0 * aa), 0.0, 1.0);
}

fn nearest_border(point: vec2<f32>, size: vec2<f32>, widths: vec4<f32>) -> u32 {
  let distance = vec4(point.y, size.x - point.x, size.y - point.y, point.x);
  let score = select(vec4(1.0e20), distance / max(widths, vec4(0.0001)), widths > vec4(0.0));
  let horizontal = select(0u, 2u, score.z < score.x);
  let vertical = select(1u, 3u, score.w < score.y);
  return select(horizontal, vertical, score[vertical] < score[horizontal]);
}

fn quad_dash(point: vec2<f32>, size: vec2<f32>, radii: vec4<f32>, widths: vec4<f32>,
             corner: u32, mirrored: vec2<f32>, aa: f32) -> f32 {
  let straight = vec4(size.x, size.y, size.x, size.y) - radii - radii.yzwx;
  let along = vec4(point.x, point.y, size.x - point.x, size.y - point.y) - radii;
  let side = nearest_border(point, size, widths);
  if all(radii == vec4(0.0)) {
    let width = widths[side];
    if width <= 0.0 { return 1.0; }
    let dash = 2.0 * width;
    let available = straight[side] - dash;
    let period = available / max(1.0, floor(available / (3.0 * width)));
    if period <= dash { return 1.0; }
    return dash_alpha(along[side], period, dash, aa);
  }

  // express each straight side and following arc in periods of its own width
  let speeds = select(vec4(0.0), 1.0 / (3.0 * max(widths, vec4(0.0001))), widths > vec4(0.0));
  let next = speeds.yzwx;
  let arc_speeds = select(max(speeds, next), min(speeds, next),
    min(speeds, next) > vec4(0.0));
  let half_pi = 1.57079632679;
  let end_side = straight * speeds;
  let segments = end_side + half_pi * radii.yzwx * arc_speeds;
  let starts = vec4(0.0, segments.x, segments.x + segments.y,
    segments.x + segments.y + segments.z);
  let total = starts.w + segments.w;
  if total < 1.0 { return 1.0; }
  var speed = speeds[side];
  var at = starts[side] + clamp(along[side], 0.0, straight[side]) * speed;
  if all(mirrored > vec2(0.0)) {
    let arc = (corner + 3u) % 4u;
    let angle = atan2(mirrored.y, mirrored.x);
    let clockwise = select(angle, half_pi - angle, arc % 2u == 0u);
    speed = arc_speeds[arc];
    at = starts[arc] + end_side[arc] + clockwise * radii[corner] * speed;
  }
  if speed <= 0.0 { return 1.0; }
  return dash_alpha(at, total / floor(total), 2.0 / 3.0, aa * speed);
}

fn outline_color(item: Instance, unit: vec2<f32>, aa: f32) -> vec4<f32> {
  let radii = edges[item.links.x];
  let widths = edges[item.links.x + 1u];
  let size = item.rect.zw;
  let point = unit * size;
  let local = point - size * 0.5;
  let corner = quad_corner(local);
  let radius = radii[corner];
  let outer = rounded_distance(local, size * 0.5, radius);
  let coverage = 1.0 - smoothstep(-aa, aa, outer);
  let base = shape_fill(item, unit, aa);
  let base_color = vec4(base.rgb * base.a, base.a);
  if coverage <= 0.0 || item.stroke.a <= 0.0 || all(widths <= vec4(0.0)) {
    return base_color * coverage;
  }
  let low = widths.wx;
  let high = size - widths.yz;
  let mirrored = abs(local) - size * 0.5 + radius;
  var inner = 0.0;
  if all(high > low) {
    let sides = max(low - point, point - high);
    var distance = max(sides.x, sides.y);
    let adjacent = select(widths.wx, widths.yz, local >= vec2(0.0));
    let ellipse = vec2(radius) - adjacent;
    if all(mirrored > vec2(0.0)) && all(ellipse > vec2(0.0)) {
      if adjacent.x == adjacent.y {
        distance = max(distance, outer + adjacent.x);
      } else {
        let q = mirrored / ellipse;
        let curve = (dot(q, q) - 1.0) / max(2.0 * length(q / ellipse), 0.0001);
        distance = max(distance, curve);
      }
    }
    inner = 1.0 - smoothstep(-aa, aa, distance);
  }
  var ring = clamp(1.0 - inner / coverage, 0.0, 1.0);
  if ring <= 0.0 { return base_color * coverage; }
  if item.links.y != 0u {
    ring *= quad_dash(point, size, radii, widths, corner, mirrored, aa);
  }
  let alpha = item.stroke.a * ring;
  return (base_color * (1.0 - alpha) + vec4(item.stroke.rgb * alpha, alpha)) * coverage;
}

@fragment fn fragment(input: Vertex) -> @location(0) vec4<f32> {
  let item = items[input.index];
  let point = input.point;
  let unit = input.unit;
  let path_aa = max(0.5 * max(length(dpdx(point)), length(dpdy(point))), 0.001);
  let kind = item.params.w;
  let sprite = kind == 4.0 || kind == 6.0;
  let half_size = item.rect.zw * 0.5;
  let local = (unit - 0.5) * item.rect.zw;
  var radius = item.params.x;
  let radii = bitcast<vec4<f32>>(item.links);
  if sprite && any(radii > vec4(0.0)) { radius = radii[quad_corner(local)]; }
  let distance = rounded_distance(local, half_size, clamp(radius, 0.0, min(half_size.x, half_size.y)));
  let rect_aa = max(fwidth(distance) * 0.5, 0.001);
  let tiled = kind == 3.0 && item.params.x == 1.0;
  if !tiled && (any(point < item.clip.xy) || any(point >= item.clip.xy + item.clip.zw)) { discard; }
  if kind == 8.0 { return outline_color(item, unit, path_aa); }
  if kind == 11.0 { return box_shadow_color(item, point, path_aa); }

  let uv = item.uv.xy + unit * item.uv.zw;
  var color = item.first;
  if kind == 10.0 {
    let thickness = item.params.y;
    let wave = (unit - vec2(0.0, 0.5)) * item.rect.zw;
    let frequency = 6.2831853 / (9.0 * thickness);
    let amplitude = 0.8 * thickness;
    let phase = wave.x * frequency;
    let slope = amplitude * frequency * cos(phase);
    let distance = abs(wave.y - amplitude * sin(phase)) * inverseSqrt(1.0 + slope * slope);
    color.a *= clamp(0.5 + (0.5 * thickness - distance) / (2.0 * path_aa), 0.0, 1.0);
  } else if kind == 12.0 {
    color.a *= dot(textureSampleLevel(atlas, atlas_sampler, uv, 0.0).rgb, vec3(1.0 / 3.0));
  } else if kind == 1.0 {
    color.a *= textureSampleLevel(atlas, atlas_sampler, uv, 0.0).r;
  } else if kind == 5.0 {
    return textureSampleLevel(atlas, atlas_sampler, uv, 0.0) * color.a;
  } else if kind == 3.0 {
    let field = path_field(point, item.links, item.params.y + path_aa + 1.0);
    var fill = 1.0 - smoothstep(-path_aa, path_aa, field.x);
    if (item.links.z & 2u) != 0u && field.y < path_aa {
      fill = path_sample_coverage(point, item.links, path_aa);
    }
    let stroke = select(0.0, 1.0 - smoothstep(-path_aa, path_aa, field.y - item.params.y),
      item.params.y > 0.0);
    var base = shape_fill(item, unit, path_aa);
    base.a *= fill;
    var line = item.stroke;
    line.a *= stroke;
    return vec4(line.rgb * line.a + base.rgb * base.a * (1.0 - line.a),
      line.a + base.a * (1.0 - line.a));
  } else {
    let coverage = 1.0 - smoothstep(-rect_aa, rect_aa, distance);
    if sprite {
      var pixel = textureSampleLevel(atlas, atlas_sampler, uv, 0.0);
      if kind == 6.0 { pixel = vec4(color.rgb * pixel.a, pixel.a); }
      if item.params.y != 0.0 {
        let gray = dot(pixel.rgb, vec3(0.2126, 0.7152, 0.0722));
        pixel = vec4(vec3(gray), pixel.a);
      }
      return pixel * (color.a * coverage);
    }
    color = shape_fill(item, unit, path_aa);
    if item.params.y > 0.0 {
      let inner = 1.0 - smoothstep(-rect_aa, rect_aa, distance + item.params.y);
      color = mix(item.stroke, color, inner);
    }
    color.a *= coverage;
  }
  return vec4(color.rgb * color.a, color.a);
}
