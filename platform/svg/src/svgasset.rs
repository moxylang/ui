use crate::{MAX_SOURCE, assets::Pixels, parse_document, raster};
use resvg::usvg;
use std::{
  sync::{
    Arc, Mutex, OnceLock, PoisonError, Weak,
  },
};

type Sources = Vec<Weak<Source>>;
static SOURCES: Mutex<Sources> = Mutex::new(Vec::new());

pub(crate) struct Source {
  pub(crate) name: String,
  pub(crate) inline: bool,
  tree: OnceLock<Option<(usvg::Tree, usize)>>,
}

impl Source {
  pub(crate) fn parsed(&self) -> bool {
    self.tree.get().is_some()
  }

  pub(crate) fn tree(&self) -> Option<&usvg::Tree> {
    let (tree, _) = self.tree.get_or_init(|| {
      if self.inline {
        parse_document(&self.name, true)
      } else {
        let path = crate::bitmap::resolved(&self.name)?;
        parse_document(path.to_str()?, false)
      }
    }).as_ref()?;
    Some(tree)
  }

  pub(crate) fn encoded_bytes(&self) -> usize {
    self.tree.get().and_then(Option::as_ref).map_or(self.name.len(), |(_, bytes)| *bytes)
  }

  pub(crate) fn raster(&self, width: u32, height: u32, fit: i32, viewport: [f32; 2]) -> Option<Pixels> {
    let tree = self.tree()?;
    let mut bytes = vec![0; width as usize * height as usize * 4];
    raster(tree, width, height, fit, viewport, &mut bytes).then_some(Pixels { width, height, bytes })
  }
}

pub(crate) fn source(name: &str, inline: bool) -> Option<Arc<Source>> {
  if name.is_empty() || name.len() > MAX_SOURCE { return None }
  let mut sources = SOURCES.lock().unwrap_or_else(PoisonError::into_inner);
  sources.retain(|source| source.strong_count() > 0);
  if let Some(source) = sources.iter().filter_map(Weak::upgrade)
    .find(|source| source.inline == inline && source.name == name) {
    return Some(source);
  }
  let source = Arc::new(Source { name: name.to_owned(), inline, tree: OnceLock::new() });
  sources.push(Arc::downgrade(&source));
  Some(source)
}

pub(crate) fn forget_file(name: &str) {
  SOURCES.lock().unwrap_or_else(PoisonError::into_inner).retain(|entry| {
    entry.upgrade().is_some_and(|source| source.inline || source.name != name)
  });
}

