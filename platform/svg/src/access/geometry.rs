use accesskit::{Node, Rect, TextDirection};
use moxywgpu::TextGeometry;

pub struct Line {
  pub start: usize,
  pub end: usize,
  pub next: usize,
  pub x: f64,
  pub y: f64,
  pub height: f64,
  pub scale: f64,
  pub upstream: bool,
  pub clip: Rect,
  pub geometry: TextGeometry,
}

#[derive(Clone, Copy)]
pub struct Cell {
  left: f64,
  right: f64,
  pub rtl: bool,
}

pub fn valid_layout(value: &str, lines: &[Line]) -> bool {
  let mut at = 0;
  for line in lines {
    if line.start != at
      || value.get(line.start..line.end).is_none()
      || !matches!(
        value.get(line.end..line.next),
        Some("" | "\n" | "\r\n" | "\r")
      )
    {
      return false;
    }
    at = line.next;
  }
  !lines.is_empty() && at == value.len()
}

impl Line {
  pub fn cells(&self, offsets: &[usize]) -> Vec<Cell> {
    offsets
      .windows(2)
      .map(|pair| self.cell(pair[0], pair[1]))
      .collect()
  }

  fn cell(&self, start: usize, end: usize) -> Cell {
    let index = self
      .geometry
      .cells
      .partition_point(|cell| cell.start <= start);
    let source = index
      .checked_sub(1)
      .and_then(|index| self.geometry.cells.get(index));
    let (left, right, rtl) = if start >= self.end - self.start {
      let width = if self.geometry.cells.is_empty() && self.end != self.start {
        0.0
      } else {
        4.0
      };
      (self.geometry.end, self.geometry.end + width, false)
    } else if let Some(cell) = source.filter(|cell| cell.end >= end) {
      let size = (cell.end - cell.start) as f32;
      let step = (cell.right - cell.left) / size;
      let (a, b) = if cell.rtl {
        (cell.end - end, cell.end - start)
      } else {
        (start - cell.start, end - cell.start)
      };
      (
        cell.left + a as f32 * step,
        cell.left + b as f32 * step,
        cell.rtl,
      )
    } else {
      let caret = source.map_or(0.0, |cell| if cell.rtl { cell.left } else { cell.right });
      (caret, caret, source.is_some_and(|cell| cell.rtl))
    };
    Cell {
      left: (self.x + f64::from(left)).clamp(self.clip.x0, self.clip.x1) * self.scale,
      right: (self.x + f64::from(right)).clamp(self.clip.x0, self.clip.x1) * self.scale,
      rtl,
    }
  }

  pub fn set_bounds(&self, node: &mut Node, cells: &[Cell]) {
    let caret =
      (self.x + f64::from(self.geometry.end)).clamp(self.clip.x0, self.clip.x1) * self.scale;
    let (left, right) = if cells.is_empty() {
      (caret, caret)
    } else {
      (
        cells
          .iter()
          .map(|cell| cell.left)
          .fold(f64::INFINITY, f64::min),
        cells
          .iter()
          .map(|cell| cell.right)
          .fold(f64::NEG_INFINITY, f64::max),
      )
    };
    let top = self.y.clamp(self.clip.y0, self.clip.y1) * self.scale;
    let bottom = (self.y + self.height).clamp(self.clip.y0, self.clip.y1) * self.scale;
    let rtl = cells.first().is_some_and(|cell| cell.rtl);
    node.set_text_direction(if rtl {
      TextDirection::RightToLeft
    } else {
      TextDirection::LeftToRight
    });
    node.set_bounds(Rect::new(left, top, right, bottom));
    node.set_character_positions(
      cells
        .iter()
        .map(|cell| {
          f32::max(
            0.0,
            if rtl {
              (right - cell.right) as f32
            } else {
              (cell.left - left) as f32
            },
          )
        })
        .collect::<Vec<_>>(),
    );
    node.set_character_widths(
      cells
        .iter()
        .map(|cell| (cell.right - cell.left) as f32)
        .collect::<Vec<_>>(),
    );
  }
}
