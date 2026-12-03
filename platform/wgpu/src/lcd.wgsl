struct LcdOutput {
  @location(0) @blend_src(0) ink: vec4<f32>,
  @location(0) @blend_src(1) coverage: vec4<f32>,
}

@fragment fn lcd_fragment(input: Vertex) -> LcdOutput {
  let item = items[input.index];
  let point = input.point;
  if any(point < item.clip.xy) || any(point >= item.clip.xy + item.clip.zw) { discard; }
  let uv = item.uv.xy + input.unit * item.uv.zw;
  let mask = textureSampleLevel(atlas, atlas_sampler, uv, 0.0).rgb * item.first.a;
  let alpha = max(mask.r, max(mask.g, mask.b));
  return LcdOutput(vec4(item.first.rgb * mask, alpha), vec4(mask, alpha));
}
