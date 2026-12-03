use super::geometry::{Cell, Line, valid_layout};
use accesskit::{Node, NodeId, Role, TextPosition, TextSelection};
use unicode_segmentation::UnicodeSegmentation;

#[derive(Clone)]
pub struct Run {
  pub id: NodeId,
  start: usize,
  offsets: Vec<usize>,
}

fn characters(text: &str) -> Vec<usize> {
  let mut offsets = Vec::new();
  for (at, grapheme) in text.grapheme_indices(true) {
    if grapheme.len() <= u8::MAX as usize {
      offsets.push(at);
    } else {
      // AccessKit stores one byte count per character.
      offsets.extend(grapheme.char_indices().map(|(index, _)| at + index));
    }
  }
  offsets.push(text.len());
  offsets
}

fn append_line(
  result: &mut Vec<(Run, Node)>,
  locate: &mut impl FnMut(usize) -> NodeId,
  start: usize,
  line: &str,
  geometry: Option<&Line>,
) {
  let offsets = characters(line);
  let cells: Vec<Cell> = geometry.map_or_else(Vec::new, |line| line.cells(&offsets));
  let mut words = line.unicode_word_indices().map(|(at, _)| at).peekable();
  let mut from = 0;
  let mut previous = None;
  loop {
    let limit = (from + 256).min(offsets.len() - 1);
    let to = if geometry.is_some() && from < limit {
      let rtl = cells[from].rtl;
      from
        + cells[from..limit]
          .iter()
          .take_while(|cell| cell.rtl == rtl)
          .count()
    } else {
      limit
    };
    let byte = offsets[from];
    let end = offsets[to];
    let id = locate(result.len());
    let mut node = Node::new(Role::TextRun);
    let mut word_starts = Vec::new();
    while words.peek().is_some_and(|at| *at < end) {
      if let Some(index) = words
        .next()
        .and_then(|at| offsets[from..to].binary_search(&at).ok())
      {
        word_starts.push(index as u8);
      }
    }
    node.set_value(&line[byte..end]);
    node.set_word_starts(word_starts);
    node.set_character_lengths(
      offsets[from..=to]
        .windows(2)
        .map(|w| (w[1] - w[0]) as u8)
        .collect::<Vec<_>>(),
    );
    if let Some(line) = geometry {
      line.set_bounds(&mut node, &cells[from..to]);
    }
    if let Some(previous) = previous {
      node.set_previous_on_line(previous);
      if let Some((_, previous)) = result.last_mut() {
        previous.set_next_on_line(id);
      }
    }
    let offsets_in_run = offsets[from..=to].iter().map(|at| at - byte).collect();
    result.push((
      Run {
        id,
        start: start + byte,
        offsets: offsets_in_run,
      },
      node,
    ));
    if to == offsets.len() - 1 {
      break;
    }
    previous = Some(id);
    from = to;
  }
}

pub fn runs(
  value: &str,
  layout: &[Line],
  mut allocate: impl FnMut(usize) -> NodeId,
) -> Vec<(Run, Node)> {
  let mut result = Vec::new();
  if valid_layout(value, layout) {
    for line in layout {
      append_line(
        &mut result,
        &mut allocate,
        line.start,
        &value[line.start..line.next],
        Some(line),
      );
    }
  } else {
    let mut start = 0;
    let lines = value
      .split_inclusive('\n')
      .chain((value.is_empty() || value.ends_with('\n')).then_some(""));
    for line in lines {
      append_line(&mut result, &mut allocate, start, line, None);
      start += line.len();
    }
  }
  result
}

fn position(runs: &[Run], byte: usize, upstream: bool) -> Option<TextPosition> {
  let index = runs
    .partition_point(|run| run.start < byte || (run.start == byte && (!upstream || byte == 0)))
    .checked_sub(1)?;
  let run = &runs[index];
  let character_index = run.offsets.partition_point(|at| *at <= byte - run.start) - 1;
  Some(TextPosition {
    node: run.id,
    character_index,
  })
}

pub fn selection(
  runs: &[Run],
  anchor: usize,
  caret: usize,
  upstream: bool,
) -> Option<TextSelection> {
  let focus = position(runs, caret, upstream)?;
  let anchor = if anchor == caret {
    focus
  } else {
    position(runs, anchor, false)?
  };
  Some(TextSelection { anchor, focus })
}

pub fn byte_offset(runs: &[Run], at: TextPosition) -> Option<usize> {
  let run = runs.iter().find(|run| run.id == at.node)?;
  run
    .offsets
    .get(at.character_index)
    .map(|offset| run.start + offset)
}
