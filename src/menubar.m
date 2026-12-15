// The menu bar extra: a status item that drives the running border daemon.
//
// It lives in the same process as the renderer, so it changes the renderer's
// globals directly and then asks every border to redraw — no IPC, no second
// app to keep in sync.

#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "misc/knit.h"
#include "misc/apps.h"
#include "misc/xmas.h"
#include "misc/status_icon.h"
#include <stdio.h>

extern void knit_apply(const char* arg);   // main.c: feeds one "key=value"
extern void knit_apps_filter_changed(void); // main.c: re-run the app gate
extern bool g_knit_on;

enum { KNIT_MENU_HEADER_TAG = 0x6864 };   // a label, not a command

// One running app, as the Apps menu sees it. Read from AppKit, faked in tests.
@interface KnitMenuApp : NSObject
@property(copy) NSString* bundleID;
@property(copy) NSString* name;
@property(strong) NSImage* icon;
@property pid_t pid;
@property BOOL regular;   // has a Dock icon
@end
@implementation KnitMenuApp
@end

static NSArray<KnitMenuApp*>* knit_menu_candidates(void);   // every running app
static NSSet<NSNumber*>* knit_menu_window_owners(void);     // pids with eligible windows

// Which running apps the Apps menu lists, sorted by name: those in the Dock,
// any app owning a window that could wear an outfit (worn now or not), and any
// app ticked the other way, so a choice can always be undone while it runs.
static NSArray<KnitMenuApp*>* knit_menu_apps(NSArray<KnitMenuApp*>* candidates,
                                             NSSet<NSNumber*>* owners, pid_t own) {
  NSMutableArray<KnitMenuApp*>* apps = [NSMutableArray array];
  NSMutableSet<NSString*>* seen = [NSMutableSet set];
  for (KnitMenuApp* app in candidates) {
    if (app.pid == own || !app.bundleID.length || [seen containsObject:app.bundleID]) continue;
    bool chosen = knit_app_hidden(app.bundleID.UTF8String) == knit_apps_on_by_default();
    if (!app.regular && ![owners containsObject:@(app.pid)] && !chosen) continue;
    [seen addObject:app.bundleID];
    if (!app.name.length) app.name = app.bundleID;
    [apps addObject:app];
  }
  [apps sortUsingComparator:^NSComparisonResult(KnitMenuApp* a, KnitMenuApp* b) {
    return [a.name localizedStandardCompare:b.name];
  }];
  return apps;
}

#ifndef KNIT_MENU_TEST_APPS
extern int knit_window_owners(int* pids, int capacity);  // main.c

static NSImage* knit_menu_app_icon(NSImage* icon) {
  if (!icon) icon = [NSWorkspace.sharedWorkspace iconForContentType:UTTypeApplicationBundle];
  NSImage* small = [icon copy];     // never resize the shared system icon
  small.size = NSMakeSize(16, 16);
  return small;
}

static NSArray<KnitMenuApp*>* knit_menu_candidates(void) {
  NSMutableArray<KnitMenuApp*>* apps = [NSMutableArray array];
  for (NSRunningApplication* running in NSWorkspace.sharedWorkspace.runningApplications) {
    KnitMenuApp* app = [KnitMenuApp new];
    app.bundleID = running.bundleIdentifier;
    app.name = running.localizedName;
    app.icon = knit_menu_app_icon(running.icon);
    app.pid = running.processIdentifier;
    app.regular = running.activationPolicy == NSApplicationActivationPolicyRegular;
    [apps addObject:app];
  }
  return apps;
}

static NSSet<NSNumber*>* knit_menu_window_owners(void) {
  int pids[1024];
  int count = knit_window_owners(pids, 1024);
  NSMutableSet<NSNumber*>* owners = [NSMutableSet set];
  for (int i = 0; i < count; i++) [owners addObject:@(pids[i])];
  return owners;
}
#endif

// Every outfit, in menu order, for everyone's choice and each app's own.
static const struct { const char* title; int style; const char* tip; } knit_outfits[] = {
  { "🧊 Ice",         XMAS_ICE,         "Clear, glassy ice with a little snow on top and icicles below." },
  { "💡 Garland",     XMAS_GARLAND,     "A fir garland with fairy lights that glow on the window you're using." },
  { "🍪 Gingerbread", XMAS_GINGERBREAD, "An iced gingerbread cookie. Someone took a bite." },
  { "🍬 Candy Cane",  XMAS_CANDY,       "Red, white and a little green." },
};

// Menu choices survive a restart, the way a menu bar app should.
static void knit_save_prefs(void) {
  NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
  [d setBool:g_knit_on forKey:@"on"];
  [d setFloat:knit_current_width() forKey:@"width"];
  [d setObject:@(g_xmas_style_names[g_xmas_style]) forKey:@"outfit"];
  NSMutableArray* exceptions = [NSMutableArray array];
  for (int i = 0; i < knit_app_exception_count(); i++)
    [exceptions addObject:@(knit_app_exception(i))];
  [d setBool:knit_apps_on_by_default() forKey:@"appsOnByDefault"];
  [d setObject:exceptions forKey:@"appExceptions"];
  NSMutableDictionary* outfits = [NSMutableDictionary dictionary];
  for (int i = 0; i < knit_app_outfit_count(); i++)
    outfits[@(knit_app_outfit_id(i))] = @(g_xmas_style_names[knit_app_outfit_style(i)]);
  [d setObject:outfits forKey:@"appOutfits"];
}

static int knit_outfit_named(NSString* name) {
  for (int i = 0; i < XMAS_STYLE_COUNT; i++)
    if ([name isEqualToString:@(g_xmas_style_names[i])]) return i;
  return -1;
}

static void knit_load_prefs(void) {
  NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
  [d registerDefaults:@{ @"on": @YES, @"width": @12.0f, @"outfit": @"ice",
                         @"appsOnByDefault": @YES, @"appExceptions": @[] }];
  char buf[128];

  float w = [d floatForKey:@"width"];
  if (w < 2.f || w > 60.f) w = 12.f;
  snprintf(buf, sizeof buf, "width=%g", w);
  knit_apply(buf);

  NSString* outfit = [d stringForKey:@"outfit"];
  if (outfit.length) {
    snprintf(buf, sizeof buf, "xmas=%s", outfit.UTF8String);
    knit_apply(buf);
  }

  // Saved only once someone picks a look. A settings file still runs after
  // this and wins, as it does for every other setting: a dim= there changes
  // the dimming whatever look is saved here.
  NSString* inactive = [d stringForKey:@"inactive"];
  if ([inactive isEqualToString:@"inactive=colour"] || [inactive isEqualToString:@"inactive=dim"]
      || [inactive isEqualToString:@"inactive=grey"])
    knit_apply(inactive.UTF8String);

  knit_apply([d boolForKey:@"on"] ? "knit=on" : "knit=off");

  // Restored before any window is discovered, so a switched-off app never
  // flashes an outfit at launch. Anything malformed is skipped, not trusted.
  bool on = [d boolForKey:@"appsOnByDefault"];
  knit_apps_set_all(on);
  id exceptions = [d objectForKey:@"appExceptions"];
  if ([exceptions isKindOfClass:NSArray.class]) {
    for (id bundleID in exceptions)
      if ([bundleID isKindOfClass:NSString.class])
        knit_app_set_hidden([bundleID UTF8String], on);   // the other way from the default
  }

  // Apps with their own outfit; unknown outfits and malformed entries are skipped.
  knit_app_outfits_clear();
  id outfits = [d objectForKey:@"appOutfits"];
  if ([outfits isKindOfClass:NSDictionary.class]) {
    for (id bundleID in outfits) {
      id name = outfits[bundleID];
      if (![bundleID isKindOfClass:NSString.class] || ![name isKindOfClass:NSString.class]) continue;
      int style = knit_outfit_named(name);
      if (style >= 0) knit_app_set_outfit([bundleID UTF8String], style);
    }
  }
}


@interface KnitMenu : NSObject <NSMenuDelegate>
@property(strong) NSStatusItem* item;
@property(strong) id activity;
@end

@implementation KnitMenu

- (void)apply:(NSMenuItem*)sender {
  NSString* argument = sender.representedObject;
  knit_apply(argument.UTF8String);
  if ([argument hasPrefix:@"inactive="])
    [NSUserDefaults.standardUserDefaults setObject:argument forKey:@"inactive"];
  knit_save_prefs();
}

- (void)updateStatus {
  // These transparent SkyLight windows are not ordinary AppKit content.
  // Tell macOS that enabled outfits are ongoing user-visible work, while
  // still allowing the display and computer to sleep normally.
  if (g_knit_on && !self.activity) {
    self.activity = [NSProcessInfo.processInfo
      beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
      reason:@"Keep window outfits synchronized"];
  } else if (!g_knit_on && self.activity) {
    [NSProcessInfo.processInfo endActivity:self.activity];
    self.activity = nil;
  }
  // "Every app off" looks the same on screen as paused, so say which it is,
  // in the tooltip and to VoiceOver, never by dimming alone.
  bool noApps = !knit_apps_on_by_default() && knit_app_exception_count() == 0;
  NSString* status = !g_knit_on ? @"Outfits are paused"
                   : noApps     ? @"Outfits are off for all apps"
                                : @"Outfits are on";
  self.item.button.alphaValue = g_knit_on && !noApps ? 1.0 : 0.45;
  self.item.button.toolTip = [@"Window Xmas — " stringByAppendingString:status.lowercaseString];
  [self.item.button setAccessibilityValue:status];
}

- (void)toggle:(NSMenuItem*)sender {
  knit_apply(g_knit_on ? "knit=off" : "knit=on");
  knit_save_prefs();
  [self updateStatus];
}

- (void)toggleApp:(NSMenuItem*)sender {
  const char* bundleID = [sender.representedObject UTF8String];
  if (!knit_app_set_hidden(bundleID, !knit_app_hidden(bundleID))) return;
  knit_save_prefs();
  knit_apps_filter_changed();
  [self updateStatus];
}

- (void)setAllApps:(NSMenuItem*)sender {
  if (!knit_apps_set_all([sender.representedObject boolValue])) return;
  knit_save_prefs();
  knit_apps_filter_changed();
  [self updateStatus];
}

// One app's outfit: everyone's (-1), its own (an xmas_style), or none (-2).
enum { KNIT_APP_SAME = -1, KNIT_APP_NONE = -2 };

- (void)chooseAppOutfit:(NSMenuItem*)sender {
  NSArray* choice = sender.representedObject;
  const char* bundleID = [choice[0] UTF8String];
  int style = [choice[1] intValue];
  bool hiddenChanged = knit_app_set_hidden(bundleID, style == KNIT_APP_NONE);
  bool outfitChanged = style != KNIT_APP_NONE
                       && knit_app_set_outfit(bundleID, style >= 0 ? style : -1);
  if (!hiddenChanged && !outfitChanged) return;
  knit_save_prefs();
  if (hiddenChanged) knit_apps_filter_changed();
  // Redraw every outfit: an app's windows may now need a different one, and
  // a different amount of room round them.
  char buf[64];
  snprintf(buf, sizeof buf, "xmas=%s", g_xmas_style_names[g_xmas_style]);
  knit_apply(buf);
  [self updateStatus];
}

- (NSMenuItem*)addApp:(KnitMenuApp*)app to:(NSMenu*)menu {
  NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:app.name
                                                action:@selector(toggleApp:)
                                         keyEquivalent:@""];
  item.target = self;
  item.representedObject = app.bundleID;
  item.image = app.icon;
  const char* bundleID = app.bundleID.UTF8String;
  bool hidden = knit_app_hidden(bundleID);
  int own = knit_app_outfit(bundleID);
  item.state = hidden ? NSControlStateValueOff : NSControlStateValueOn;
  item.enabled = YES;

  // Its own submenu: follow everyone, wear an outfit of its own, or none.
  NSMenu* choices = [[NSMenu alloc] initWithTitle:app.name];
  choices.autoenablesItems = NO;
  NSMenuItem* same = [self add:choices title:@"Same as Everyone" arg:nil on:!hidden && own < 0];
  same.action = @selector(chooseAppOutfit:);
  same.representedObject = @[app.bundleID, @(KNIT_APP_SAME)];
  [choices addItem:[NSMenuItem separatorItem]];
  for (size_t i = 0; i < sizeof knit_outfits / sizeof knit_outfits[0]; i++) {
    NSMenuItem* outfit = [self add:choices title:@(knit_outfits[i].title) arg:nil
                                on:!hidden && own == knit_outfits[i].style];
    outfit.action = @selector(chooseAppOutfit:);
    outfit.representedObject = @[app.bundleID, @(knit_outfits[i].style)];
  }
  [choices addItem:[NSMenuItem separatorItem]];
  NSMenuItem* none = [self add:choices title:@"No Outfit" arg:nil on:hidden];
  none.action = @selector(chooseAppOutfit:);
  none.representedObject = @[app.bundleID, @(KNIT_APP_NONE)];
  item.submenu = choices;

  [menu addItem:item];
  return item;
}

- (void)addHeader:(NSString*)title to:(NSMenu*)menu {
  NSMenuItem* header;
  if (@available(macOS 14.0, *)) header = [NSMenuItem sectionHeaderWithTitle:title];
  else header = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
  header.enabled = NO;
  header.tag = KNIT_MENU_HEADER_TAG;
  [menu addItem:header];
}

// Every open app, ticked while it wears an outfit, then the two ways to reset
// them all. Each reset is dimmed when it would change nothing, so the pair
// also shows at a glance whether everything is on or off.
- (void)buildApps:(NSMenu*)menu {
  NSArray<KnitMenuApp*>* apps = knit_menu_apps(knit_menu_candidates(), knit_menu_window_owners(),
                                               NSProcessInfo.processInfo.processIdentifier);
  for (KnitMenuApp* app in apps) [self addApp:app to:menu];
  if (!apps.count) [self addHeader:@"No Available Apps" to:menu];

  [menu addItem:[NSMenuItem separatorItem]];
  bool uniform = knit_app_exception_count() == 0;
  NSMenuItem* allOn = [self add:menu title:@"Turn On for All Apps" arg:nil on:NO];
  allOn.action = @selector(setAllApps:);
  allOn.representedObject = @YES;
  allOn.enabled = !(uniform && knit_apps_on_by_default());
  NSMenuItem* allOff = [self add:menu title:@"Turn Off for All Apps" arg:nil on:NO];
  allOff.action = @selector(setAllApps:);
  allOff.representedObject = @NO;
  allOff.enabled = !(uniform && !knit_apps_on_by_default());
}

- (void)quit:(id)sender { [NSApp terminate:nil]; }

- (NSMenuItem*)add:(NSMenu*)menu title:(NSString*)t arg:(NSString*)a on:(BOOL)on {
  NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:t
                                              action:@selector(apply:)
                                       keyEquivalent:@""];
  mi.target = self;
  mi.representedObject = a;
  mi.state = on ? NSControlStateValueOn : NSControlStateValueOff;
  mi.enabled = YES;
  [menu addItem:mi];
  return mi;
}

- (NSMenu*)submenu:(NSMenu*)menu title:(NSString*)title {
  NSMenu* submenu = [[NSMenu alloc] initWithTitle:title];
  submenu.autoenablesItems = NO;
  NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
  item.submenu = submenu;
  item.enabled = YES;
  [menu addItem:item];
  return submenu;
}

- (void)addAction:(NSMenu*)menu title:(NSString*)title selector:(SEL)selector {
  NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:selector keyEquivalent:@""];
  item.target = self;
  item.enabled = YES;
  [menu addItem:item];
}

// Rebuilt each time it opens, so the ticks always show the live state.
- (void)menuNeedsUpdate:(NSMenu*)menu {
  [self updateStatus];
  [self rebuild:menu];
}

- (void)rebuild:(NSMenu*)menu {
  [menu removeAllItems];
  [self addAction:menu title:@"Show Christmas Outfits" selector:@selector(toggle:)];
  [menu itemAtIndex:0].state = g_knit_on ? NSControlStateValueOn : NSControlStateValueOff;

  [menu addItem:[NSMenuItem separatorItem]];
  [self addHeader:@"Outfit" to:menu];
  for (size_t i = 0; i < sizeof knit_outfits / sizeof knit_outfits[0]; i++) {
    NSMenuItem* outfit = [self add:menu title:[NSString stringWithUTF8String:knit_outfits[i].title]
        arg:[NSString stringWithFormat:@"xmas=%s", g_xmas_style_names[knit_outfits[i].style]]
        on:g_xmas_style == knit_outfits[i].style];
    outfit.toolTip = [NSString stringWithUTF8String:knit_outfits[i].tip];
  }
  [menu addItem:[NSMenuItem separatorItem]];

  [self buildApps:[self submenu:menu title:@"Apps"]];

  NSMenu* widths = [self submenu:menu title:@"Border Width"];
  float width = knit_current_width();
  const struct { const char* name; float value; } widthChoices[] = {
    { "Slim", 6 }, { "Narrow", 8 }, { "Medium", 12 }, { "Regular", 14 }, { "Wide", 18 }, { "Extra Wide", 28 }
  };
  BOOL standardWidth = NO;
  for (size_t i = 0; i < sizeof widthChoices / sizeof widthChoices[0]; i++) {
    BOOL selected = fabsf(width - widthChoices[i].value) < 0.001f;
    standardWidth |= selected;
    [self add:widths title:[NSString stringWithFormat:@"%s · %g pt", widthChoices[i].name, widthChoices[i].value]
        arg:[NSString stringWithFormat:@"width=%g", widthChoices[i].value] on:selected];
  }
  if (!standardWidth) {
    [widths addItem:[NSMenuItem separatorItem]];
    [self add:widths title:[NSString stringWithFormat:@"Custom · %g pt", width]
        arg:[NSString stringWithFormat:@"width=%g", width] on:YES];
  }

  NSMenu* inactive = [self submenu:menu title:@"Inactive Windows"];
  BOOL grey = g_knit_grey > 0.001f, dimmed = !grey && g_knit_dim > 0.001f;
  [self add:inactive title:@"Full Colour" arg:@"inactive=colour" on:!grey && !dimmed].toolTip =
      @"Windows in the background keep their outfit's colours.";
  [self add:inactive title:@"Dimmed" arg:@"inactive=dim" on:dimmed].toolTip =
      @"Windows in the background wear a darker outfit.";
  [self add:inactive title:@"Grey" arg:@"inactive=grey" on:grey].toolTip =
      @"Only the window you're using wears colour.";

  [menu addItem:[NSMenuItem separatorItem]];
  NSMenuItem* quit = [[NSMenuItem alloc] initWithTitle:@"Quit Window Xmas"
                                             action:@selector(quit:) keyEquivalent:@"q"];
  quit.target = self;
  quit.enabled = YES;
  [menu addItem:quit];
}
@end

static KnitMenu* g_menu = nil;

// The status item MUST be created after the application has finished
// launching. Built before [NSApp run], it draws its icon but its menu never
// opens — which looks exactly like a dead click.
@interface KnitAppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation KnitAppDelegate
- (void)applicationDidFinishLaunching:(NSNotification*)note {
  g_menu.item = [[NSStatusBar systemStatusBar]
                  statusItemWithLength:NSSquareStatusItemLength];
  g_menu.item.button.image = knit_status_icon();
  [g_menu.item.button setAccessibilityLabel:@"Window Xmas"];

  NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Window Xmas"];
  menu.autoenablesItems = NO;
  [g_menu rebuild:menu];
  menu.delegate = g_menu;
  g_menu.item.menu = menu;

  // Show at a glance whether outfits are on. Without this the icon looks
  // identical either way, so "switched off" is indistinguishable from "broken".
  [g_menu updateStatus];
}
@end

static KnitAppDelegate* g_delegate = nil;

void knit_application_prepare(void) {
  [NSApplication.sharedApplication setActivationPolicy:NSApplicationActivationPolicyAccessory];
}

void knit_menubar_prepare(void) {
  @autoreleasepool {
    knit_load_prefs();
  }
}

void knit_menubar_start(void) {
  @autoreleasepool {
    NSApplication* app = NSApplication.sharedApplication;
    g_menu = [[KnitMenu alloc] init];
    g_delegate = [[KnitAppDelegate alloc] init];
    app.delegate = g_delegate;
    // accessory: menu bar only, no Dock icon
    [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2*NSEC_PER_SEC), dispatch_get_main_queue(), ^{
      if (getenv("KNIT_DISPLAY_TRACE")) {
        fprintf(stderr, "MENU running=%d item=%d visible=%d button=%d frame=%s\n", NSApp.running, g_menu.item != nil, g_menu.item.visible, g_menu.item.button != nil, NSStringFromRect(g_menu.item.button.window.frame).UTF8String);
      }
    });
    [app run];   // installs the status item via the delegate, then pumps
  }
}
