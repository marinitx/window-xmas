// Which apps wear outfits, as chosen in the Apps menu, and how a window's
// owner is named for it.
#import <AppKit/AppKit.h>
#include "misc/apps.h"
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// A starting point plus exceptions: every app follows g_on_by_default unless
// it is listed, and a listed app is the opposite. "Turn Off for All Apps" is
// therefore a real default that also covers apps opened later. The list grows
// as needed: a limit here would only turn a click into a silent no-op.
static bool g_on_by_default = true;
static char** g_exceptions;
static int g_exception_count, g_exception_capacity;

static int exception_index(const char* bundle_id) {
  if (!bundle_id || !*bundle_id) return -1;
  for (int i = 0; i < g_exception_count; i++)
    if (strcmp(g_exceptions[i], bundle_id) == 0) return i;
  return -1;
}

bool knit_apps_on_by_default(void) { return g_on_by_default; }

bool knit_apps_set_all(bool on) {
  assert(pthread_main_np());
  bool changed = g_on_by_default != on || g_exception_count;
  g_on_by_default = on;
  for (int i = 0; i < g_exception_count; i++) free(g_exceptions[i]);
  g_exception_count = 0;
  return changed;
}

bool knit_app_hidden(const char* bundle_id) {
  return (exception_index(bundle_id) >= 0) == g_on_by_default;
}

bool knit_app_set_hidden(const char* bundle_id, bool hidden) {
  assert(pthread_main_np());
  if (!bundle_id || !*bundle_id) return false;
  int index = exception_index(bundle_id);
  bool listed = hidden == g_on_by_default;   // listed means "differs from the default"
  if (listed) {
    if (index >= 0) return false;
    if (g_exception_count == g_exception_capacity) {
      int capacity = g_exception_capacity ? g_exception_capacity * 2 : 16;
      char** grown = realloc(g_exceptions, sizeof(*grown) * (size_t)capacity);
      if (!grown) return false;
      g_exceptions = grown;
      g_exception_capacity = capacity;
    }
    char* copy = strdup(bundle_id);
    if (!copy) return false;
    g_exceptions[g_exception_count++] = copy;
    return true;
  }
  if (index < 0) return false;
  // Keep insertion order so the saved list is stable across launches.
  free(g_exceptions[index]);
  memmove(g_exceptions + index, g_exceptions + index + 1,
          sizeof(*g_exceptions) * (size_t)(g_exception_count - index - 1));
  g_exception_count--;
  return true;
}

int knit_app_exception_count(void) { return g_exception_count; }

const char* knit_app_exception(int index) {
  return index >= 0 && index < g_exception_count ? g_exceptions[index] : NULL;
}

// Ask AppKit, the same source the Apps menu lists, rather than guessing from
// the executable's path: a running app need not live at an ".app" path. Chrome,
// for one, runs from a temporary "Google Chrome.app.bundle" clone after an update.
bool knit_pid_hidden(int pid) {
  assert(pthread_main_np());
  if (g_on_by_default && !g_exception_count) return false;   // the usual case
  @autoreleasepool {
    NSString* identifier = pid > 0
      ? [NSRunningApplication runningApplicationWithProcessIdentifier:pid].bundleIdentifier
      : nil;
    // Without an identifier it cannot be listed, so it follows the default.
    if (!identifier.length) return !g_on_by_default;
    return knit_app_hidden(identifier.UTF8String);
  }
}

// Which outfit an app wears when it should not follow the one chosen for
// everyone. Keyed by bundle identifier, like the choices above, and kept in
// the order they were made so the saved list is stable across launches.
static char** g_outfit_ids;
static int* g_outfit_styles;
static int g_outfit_count, g_outfit_capacity;

static int outfit_index(const char* bundle_id) {
  if (!bundle_id || !*bundle_id) return -1;
  for (int i = 0; i < g_outfit_count; i++)
    if (strcmp(g_outfit_ids[i], bundle_id) == 0) return i;
  return -1;
}

int knit_app_outfit(const char* bundle_id) {
  int index = outfit_index(bundle_id);
  return index >= 0 ? g_outfit_styles[index] : -1;
}

bool knit_app_set_outfit(const char* bundle_id, int style) {
  assert(pthread_main_np());
  if (!bundle_id || !*bundle_id) return false;
  int index = outfit_index(bundle_id);
  if (style < 0) {
    if (index < 0) return false;
    free(g_outfit_ids[index]);
    memmove(g_outfit_ids + index, g_outfit_ids + index + 1,
            sizeof(*g_outfit_ids) * (size_t)(g_outfit_count - index - 1));
    memmove(g_outfit_styles + index, g_outfit_styles + index + 1,
            sizeof(*g_outfit_styles) * (size_t)(g_outfit_count - index - 1));
    g_outfit_count--;
    return true;
  }
  if (index >= 0) {
    if (g_outfit_styles[index] == style) return false;
    g_outfit_styles[index] = style;
    return true;
  }
  if (g_outfit_count == g_outfit_capacity) {
    int capacity = g_outfit_capacity ? g_outfit_capacity * 2 : 16;
    char** ids = realloc(g_outfit_ids, sizeof(*ids) * (size_t)capacity);
    if (!ids) return false;
    g_outfit_ids = ids;
    int* styles = realloc(g_outfit_styles, sizeof(*styles) * (size_t)capacity);
    if (!styles) return false;
    g_outfit_styles = styles;
    g_outfit_capacity = capacity;
  }
  char* copy = strdup(bundle_id);
  if (!copy) return false;
  g_outfit_ids[g_outfit_count] = copy;
  g_outfit_styles[g_outfit_count++] = style;
  return true;
}

int knit_app_outfit_count(void) { return g_outfit_count; }

const char* knit_app_outfit_id(int index) {
  return index >= 0 && index < g_outfit_count ? g_outfit_ids[index] : NULL;
}

int knit_app_outfit_style(int index) {
  return index >= 0 && index < g_outfit_count ? g_outfit_styles[index] : -1;
}

void knit_app_outfits_clear(void) {
  assert(pthread_main_np());
  for (int i = 0; i < g_outfit_count; i++) free(g_outfit_ids[i]);
  g_outfit_count = 0;
}

int knit_pid_outfit(int pid) {
  assert(pthread_main_np());
  if (!g_outfit_count) return -1;   // the usual case: everyone wears the same
  @autoreleasepool {
    NSString* identifier = pid > 0
      ? [NSRunningApplication runningApplicationWithProcessIdentifier:pid].bundleIdentifier
      : nil;
    return identifier.length ? knit_app_outfit(identifier.UTF8String) : -1;
  }
}
