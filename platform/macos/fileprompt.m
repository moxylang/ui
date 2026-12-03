#import "fileprompt.h"

#include "../platform.h"

static NSMutableDictionary<NSNumber *, NSSavePanel *> *panels;

int mxp_prompt_mixed_paths(void) { return 1; }

int mxp_prompt_paths(int token, int request, int flags, const char *title,
    const char *directory, const char *name, MxPathResult result) {
  NSWindow *window = mx_mac_window(token);
  if (!NSThread.isMainThread || !window || !result || window.attachedSheet) return 0;
  NSString *caption = title ? [NSString stringWithUTF8String:title] : nil;
  NSString *folder = directory ? [NSString stringWithUTF8String:directory] : nil;
  NSString *filename = name ? [NSString stringWithUTF8String:name] : nil;
  BOOL save = (flags & MX_PATH_SAVE) != 0;
  NSSavePanel *panel;
  if (save) {
    panel = [NSSavePanel savePanel];
    if (filename.length) panel.nameFieldStringValue = filename;
  } else {
    NSOpenPanel *open = [NSOpenPanel openPanel];
    open.canChooseFiles = (flags & MX_PATH_FILES) != 0;
    open.canChooseDirectories = (flags & MX_PATH_DIRECTORIES) != 0;
    open.allowsMultipleSelection = (flags & MX_PATH_MULTIPLE) != 0;
    panel = open;
  }
  if (!panel) return 0;
  if (caption.length) panel.title = caption;
  if (folder.length) panel.directoryURL = [NSURL fileURLWithPath:folder isDirectory:YES];

  NSNumber *key = @(request);
  if (!panels) panels = [NSMutableDictionary new];
  if (panels[key]) return 0;
  panels[key] = panel;
  [panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
    if (panels[key] != panel) return;
    [panels removeObjectForKey:key];
    if (response != NSModalResponseOK) { result(request, MX_PATH_CANCELLED, NULL); return; }
    NSArray<NSURL *> *urls = save ? (panel.URL ? @[panel.URL] : @[])
      : ((NSOpenPanel *)panel).URLs;
    for (NSURL *url in urls) {
      if (!url.isFileURL || !url.path.UTF8String) {
        result(request, MX_PATH_ERROR, "The file picker returned an invalid path.");
        return;
      }
    }
    if (!urls.count) { result(request, MX_PATH_ERROR, "The file picker returned no paths."); return; }
    for (NSURL *url in urls) result(request, MX_PATH_ITEM, url.path.UTF8String);
    result(request, MX_PATH_SELECTED, NULL);
  }];
  return 1;
}

void mxp_cancel_path_prompt(int request) {
  NSNumber *key = @(request);
  NSSavePanel *panel = panels[key];
  [panels removeObjectForKey:key];
  [panel cancel:nil];
}

void mx_mac_prompts_reset(void) {
  for (NSNumber *key in panels.allKeys) mxp_cancel_path_prompt(key.intValue);
  panels = nil;
}
