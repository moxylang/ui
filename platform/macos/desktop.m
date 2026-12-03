#import "renderer.h"
#import <AppKit/NSWorkspace.h>
#include "../platform.h"

int mxp_open_url(const char *url) {
  if (!url || !*url) return 0;
  NSString *value = [NSString stringWithUTF8String:url];
  NSURL *target = value ? [NSURL URLWithString:value] : nil;
  return target.scheme.length && [NSWorkspace.sharedWorkspace openURL:target];
}

static NSString *local_path(const char *path) {
  if (!path || !*path) return nil;
  NSString *name = [NSString stringWithUTF8String:path];
  NSString *absolute = name ? mx_asset_path(name) : nil;
  return absolute && [NSFileManager.defaultManager fileExistsAtPath:absolute] ? absolute : nil;
}

int mxp_open_with_system(const char *path) {
  NSString *target = local_path(path);
  return target && [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:target]];
}

int mxp_reveal_path(const char *path) {
  NSString *target = local_path(path);
  return target && [NSWorkspace.sharedWorkspace selectFile:target inFileViewerRootedAtPath:@""];
}
