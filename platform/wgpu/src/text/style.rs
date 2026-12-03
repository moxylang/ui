#[derive(Default)]
pub(super) struct Style {
  pub size: f32,
  pub font: i32,
  pub family: String,
  pub fallbacks: String,
  pub weight: i32,
  pub slant: i32,
  pub effects: i32,
  pub color: Option<u32>,
  pub features: Vec<([u8; 4], u32)>,
}

pub(super) fn features(settings: &str) -> Vec<([u8; 4], u32)> {
  let mut features = Vec::new();
  for part in settings.split(',') {
    let Some((tag, value)) = part.split_once('=') else {
      continue;
    };
    let tag = tag.trim();
    if let (Ok(bytes), Ok(value)) = (<[u8; 4]>::try_from(tag.as_bytes()), value.trim().parse()) {
      if tag.is_ascii() {
        features.push((bytes, value));
      }
    }
  }
  features
}

impl Style {
  pub fn weight(&self) -> u16 {
    let base = if self.weight > 0 {
      self.weight.clamp(100, 900)
    } else if self.font == 1 {
      600
    } else {
      400
    };
    (if self.effects & 1 != 0 {
      base.max(700)
    } else {
      base
    }) as u16
  }

  pub fn slant(&self) -> i32 {
    if self.effects & 2 != 0 || self.slant == 1 {
      1
    } else if self.slant == 2 {
      2
    } else {
      0
    }
  }
}
