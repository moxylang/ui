use super::{
  geometry::Line,
  text::{Run, byte_offset, runs as text_runs, selection},
};
use accesskit::{
  Action, ActionData, ActionRequest, Node, NodeId, Rect, Role, Toggled, TreeId, TreeInfo,
  TreeUpdate,
};
use std::{
  collections::HashMap,
  ffi::{CString, c_long},
};

// the Moxy accessibility ABI is declared in platform.h.
const DECREMENT: i32 = -1;
const PRESS: i32 = 0;
const INCREMENT: i32 = 1;
pub const FOCUS: i32 = 2;
const REPLACE_TEXT: i32 = 3;
const SET_VALUE: i32 = 4;
const SELECT_TEXT: i32 = 5;
const ROOT: NodeId = NodeId(0);

pub struct Element<'a> {
  pub key: &'a str,
  pub parent: &'a str,
  pub role: Role,
  pub label: &'a str,
  pub value: &'a str,
  pub bounds: Rect,
  pub focused: bool,
  pub focusable: bool,
  pub disabled: bool,
  pub anchor: c_long,
  pub caret: c_long,
}

#[derive(Clone)]
struct Entry {
  key: CString,
  runs: Vec<Run>,
}

pub struct Command {
  pub key: CString,
  pub kind: i32,
  pub value: Option<CString>,
  pub start: c_long,
  pub end: c_long,
}

#[derive(Clone)]
pub struct Snapshot {
  pub update: TreeUpdate,
  keys: HashMap<(String, Role), NodeId>,
  entries: HashMap<NodeId, Entry>,
  nodes: HashMap<NodeId, usize>,
}

impl Snapshot {
  pub fn new(title: &str) -> Self {
    let mut root = Node::new(Role::Window);
    root.set_label(title);
    let mut tree = TreeInfo::new(ROOT);
    tree.toolkit_name = Some("Moxy UI".into());
    Self {
      update: TreeUpdate {
        nodes: vec![(ROOT, root)],
        tree: Some(tree),
        tree_id: TreeId::ROOT,
        focus: ROOT,
      },
      keys: HashMap::new(),
      entries: HashMap::new(),
      nodes: HashMap::from([(ROOT, 0)]),
    }
  }

  fn push(&mut self, id: NodeId, node: Node) {
    self.nodes.insert(id, self.update.nodes.len());
    self.update.nodes.push((id, node));
  }

  fn node(&self, id: NodeId) -> Option<&Node> {
    Some(&self.update.nodes[*self.nodes.get(&id)?].1)
  }

  pub fn add(&mut self, old: Option<&Self>, next: &mut u64, element: Element<'_>, lines: &[Line]) {
    let Element {
      key,
      parent,
      role,
      label,
      value,
      bounds,
      focused,
      focusable,
      disabled,
      anchor,
      caret,
    } = element;
    let map_key = (key.to_owned(), role);
    if self.keys.contains_key(&map_key) {
      return;
    }
    let parent = if parent.is_empty() {
      ROOT
    } else {
      let Some(parent) = self.keys.get(&(parent.to_owned(), Role::Dialog)) else {
        return;
      };
      *parent
    };
    let id = old
      .and_then(|old| old.keys.get(&map_key).copied())
      .unwrap_or_else(|| allocate(next));
    let previous = old.and_then(|old| old.entries.get(&id));
    let Ok(key) = CString::new(key) else { return };
    let mut node = Node::new(role);
    let mut runs = Vec::new();
    if role == Role::Label {
      node.set_value(label);
    } else if !label.is_empty() {
      node.set_label(label);
    }
    node.set_bounds(bounds);
    if disabled {
      node.set_disabled();
    } else if focusable {
      node.add_action(Action::Focus);
    }
    if focused && focusable && !disabled {
      self.update.focus = id;
    }
    match role {
      Role::Dialog => {
        node.set_modal();
        if !value.is_empty() {
          node.set_description(value);
        }
      }
      Role::Button | Role::CheckBox => {
        if !disabled {
          node.add_action(Action::Click);
        }
        if role == Role::CheckBox {
          node.set_toggled(if value == "1" {
            Toggled::True
          } else {
            Toggled::False
          });
        }
      }
      Role::Slider => {
        let amount = value
          .parse::<f64>()
          .ok()
          .filter(|v| v.is_finite())
          .unwrap_or(0.0);
        node.set_numeric_value(amount.clamp(0.0, 1.0));
        node.set_min_numeric_value(0.0);
        node.set_max_numeric_value(1.0);
        node.set_numeric_value_step(0.05);
        node.set_numeric_value_jump(1.0);
        if !disabled {
          node.add_action(Action::SetValue);
          node.add_action(Action::Increment);
          node.add_action(Action::Decrement);
        }
      }
      Role::TextInput | Role::MultilineTextInput => {
        node.set_value(value);
        if !disabled {
          node.add_action(Action::SetValue);
          node.add_action(Action::SetTextSelection);
        }
        for (run, text) in text_runs(value, lines, |index| {
          previous
            .and_then(|entry| entry.runs.get(index))
            .map_or_else(|| allocate(next), |run| run.id)
        }) {
          self.push(run.id, text);
          runs.push(run);
        }
        node.set_children(runs.iter().map(|run| run.id).collect::<Vec<_>>());
        if let (Ok(anchor), Ok(caret)) = (usize::try_from(anchor), usize::try_from(caret)) {
          let upstream = lines.iter().any(|line| line.upstream && line.end == caret);
          if let Some(selection) = selection(&runs, anchor, caret, upstream) {
            node.set_text_selection(selection);
          }
        }
      }
      _ => {}
    }
    self.update.nodes[self.nodes[&parent]].1.push_child(id);
    self.push(id, node);
    self.keys.insert(map_key, id);
    self.entries.insert(id, Entry { key, runs });
  }

  pub fn changes(&self, old: &Self) -> TreeUpdate {
    TreeUpdate {
      nodes: self
        .update
        .nodes
        .iter()
        .filter(|(id, node)| old.node(*id) != Some(node))
        .cloned()
        .collect(),
      tree: None,
      tree_id: TreeId::ROOT,
      focus: self.update.focus,
    }
  }

  pub fn set_title(&mut self, title: &str) {
    self.update.nodes[self.nodes[&ROOT]].1.set_label(title);
  }

  pub fn root_update(&self) -> TreeUpdate {
    TreeUpdate {
      nodes: vec![self.update.nodes[self.nodes[&ROOT]].clone()],
      tree: None,
      tree_id: TreeId::ROOT,
      focus: self.update.focus,
    }
  }

  pub fn command(&self, request: ActionRequest) -> Option<Command> {
    if request.target_tree != TreeId::ROOT {
      return None;
    }
    let node = self.node(request.target_node)?;
    let entry = self.entries.get(&request.target_node)?;
    if node.is_disabled() || !node.supports_action(request.action) {
      return None;
    }
    let mut command = Command {
      key: entry.key.clone(),
      kind: PRESS,
      value: None,
      start: -1,
      end: -1,
    };
    command.kind = match (request.action, request.data) {
      (Action::Click, _) => PRESS,
      (Action::Focus, _) => FOCUS,
      (Action::Increment, _) => INCREMENT,
      (Action::Decrement, _) => DECREMENT,
      (Action::SetValue, Some(ActionData::NumericValue(value)))
        if node.role() == Role::Slider && value.is_finite() =>
      {
        command.value = CString::new(value.clamp(0.0, 1.0).to_string()).ok();
        SET_VALUE
      }
      (Action::SetValue, Some(ActionData::Value(value))) if !entry.runs.is_empty() => {
        command.value = Some(CString::new(value.as_bytes()).ok()?);
        REPLACE_TEXT
      }
      (Action::SetTextSelection, Some(ActionData::SetTextSelection(selection))) => {
        command.start = c_long::try_from(byte_offset(&entry.runs, selection.anchor)?).ok()?;
        command.end = c_long::try_from(byte_offset(&entry.runs, selection.focus)?).ok()?;
        SELECT_TEXT
      }
      _ => return None,
    };
    Some(command)
  }
}

fn allocate(next: &mut u64) -> NodeId {
  let id = NodeId(*next);
  *next += 1;
  id
}
