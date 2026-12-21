// Native menu and action checks. Preferences are an in-memory fake; no app runs.
#import <Cocoa/Cocoa.h>
#include <assert.h>

@interface KnitTestDefaults : NSObject
@property(strong) NSMutableDictionary* values;
+ (instancetype)standardUserDefaults;
- (void)registerDefaults:(NSDictionary*)defaults;
- (void)setBool:(BOOL)value forKey:(NSString*)key;
- (void)setInteger:(NSInteger)value forKey:(NSString*)key;
- (void)setFloat:(float)value forKey:(NSString*)key;
- (void)setObject:(id)value forKey:(NSString*)key;
- (BOOL)boolForKey:(NSString*)key;
- (NSInteger)integerForKey:(NSString*)key;
- (float)floatForKey:(NSString*)key;
- (NSString*)stringForKey:(NSString*)key;
- (id)objectForKey:(NSString*)key;
@end
@implementation KnitTestDefaults
+ (instancetype)standardUserDefaults {
  static KnitTestDefaults* defaults;
  if (!defaults) { defaults = [self new]; defaults.values = [NSMutableDictionary dictionary]; }
  return defaults;
}
- (void)registerDefaults:(NSDictionary*)defaults {
  for (NSString* key in defaults) if (!self.values[key]) self.values[key] = defaults[key];
}
- (void)setBool:(BOOL)value forKey:(NSString*)key { self.values[key] = @(value); }
- (void)setInteger:(NSInteger)value forKey:(NSString*)key { self.values[key] = @(value); }
- (void)setFloat:(float)value forKey:(NSString*)key { self.values[key] = @(value); }
- (void)setObject:(id)value forKey:(NSString*)key { self.values[key] = value; }
- (BOOL)boolForKey:(NSString*)key { return [self.values[key] boolValue]; }
- (NSInteger)integerForKey:(NSString*)key { return [self.values[key] integerValue]; }
- (float)floatForKey:(NSString*)key { return [self.values[key] floatValue]; }
- (NSString*)stringForKey:(NSString*)key { return self.values[key]; }
- (id)objectForKey:(NSString*)key { return self.values[key]; }
@end

#define NSUserDefaults KnitTestDefaults
#define KNIT_MENU_TEST_APPS
#include "../src/menubar.m"
#undef NSUserDefaults

// Apps are faked: tests must not depend on what happens to be running.
static NSMutableArray<KnitMenuApp*>* running_apps;
static NSMutableSet<NSNumber*>* window_owners;
static int filter_changes;
static pid_t next_pid = 1000;
static KnitMenuApp* app_with(NSString* bundleID, NSString* name, BOOL regular) {
  KnitMenuApp* app = [KnitMenuApp new];
  app.bundleID = bundleID;
  app.name = name;
  app.regular = regular;
  app.pid = next_pid++;
  return app;
}
static KnitMenuApp* fake_app(NSString* bundleID, NSString* name) { return app_with(bundleID, name, YES); }
static NSArray<KnitMenuApp*>* knit_menu_candidates(void) { return running_apps; }
static NSSet<NSNumber*>* knit_menu_window_owners(void) { return window_owners; }
void knit_apps_filter_changed(void) { filter_changes++; }
static NSArray<NSString*>* titles(NSMenu* menu) {
  NSMutableArray* result = [NSMutableArray array];
  for (NSMenuItem* item in menu.itemArray) [result addObject:item.isSeparatorItem ? @"-" : item.title];
  return result;
}
static NSArray* saved_exceptions(void) {
  return [[KnitTestDefaults standardUserDefaults] objectForKey:@"appExceptions"];
}
static bool saved_on_by_default(void) {
  return [[KnitTestDefaults standardUserDefaults] boolForKey:@"appsOnByDefault"];
}

bool g_knit_on = true;
float g_knit_dim, g_knit_grey;
static float current_width = 10;

float knit_current_width(void) { return current_width; }
void knit_apply(const char* argument) {
  if (sscanf(argument, "width=%f", &current_width) == 1) {
  } else if (!strncmp(argument, "xmas=", 5)) {
    for (int i = 0; i < XMAS_STYLE_COUNT; i++)
      if (!strcmp(argument + 5, g_xmas_style_names[i])) g_xmas_style = i;
  } else if (!strncmp(argument, "knit=", 5)) g_knit_on = !strcmp(argument + 5, "on");
  else if (!strcmp(argument, "inactive=colour")) { g_knit_dim = 0; g_knit_grey = 0; }
  else if (!strcmp(argument, "inactive=dim")) { g_knit_dim = KNIT_INACTIVE_DIM; g_knit_grey = 0; }
  else if (!strcmp(argument, "inactive=grey")) { g_knit_dim = 0; g_knit_grey = 1; }
}

static NSMenu* submenu(NSMenu* menu, NSString* title) {
  NSMenuItem* item = [menu itemWithTitle:title];
  assert(item && item.submenu);
  return item.submenu;
}
// Apps ticked in the Apps menu, not counting the ticks in their own submenus.
static int apps_on(NSMenu* menu) {
  int count = 0;
  for (NSMenuItem* item in menu.itemArray) count += item.submenu && item.state == NSControlStateValueOn;
  return count;
}
static int checked_count(NSMenu* menu) {
  int count = 0;
  for (NSMenuItem* item in menu.itemArray) {
    count += item.state == NSControlStateValueOn;
    if (item.submenu) count += checked_count(item.submenu);
  }
  return count;
}
static void check_actions(NSMenu* menu) {
  for (NSMenuItem* item in menu.itemArray) {
    if (item.isSeparatorItem) continue;
    if (item.tag == KNIT_MENU_HEADER_TAG) { assert(!item.enabled && !item.action); continue; }
    // Only the two resets may be dimmed, and only when they would change nothing.
    assert(item.enabled || item.action == @selector(setAllApps:));
    if (item.submenu) { assert(item.submenu.numberOfItems > 0); check_actions(item.submenu); }
    else assert(item.action && item.target);
  }
}

static NSArray<NSString*>* listed(NSArray<KnitMenuApp*>* apps) {
  NSMutableArray* names = [NSMutableArray array];
  for (KnitMenuApp* app in apps) [names addObject:app.name];
  return names;
}

static void test_listing(void) {
  knit_apps_set_all(true);
  KnitMenuApp* safari = app_with(@"com.apple.Safari", @"Safari", YES);
  KnitMenuApp* raycast = app_with(@"com.raycast.macos", @"Raycast", NO);   // menu bar only
  KnitMenuApp* agent = app_with(@"com.example.agent", @"Agent", NO);       // no windows
  KnitMenuApp* nameless = app_with(@"com.example.nameless", @"", YES);
  KnitMenuApp* anonymous = app_with(nil, @"Script", YES);                  // no identifier
  KnitMenuApp* second = app_with(@"com.apple.Safari", @"Safari", YES);     // another copy
  KnitMenuApp* itself = app_with(@"local.windowxmas.app", @"Window Xmas", YES);
  NSArray* all = @[safari, raycast, agent, nameless, anonymous, second, itself];
  NSSet* owners = [NSSet setWithObjects:@(raycast.pid), nil];

  // Dock apps and window owners; never ourselves, never twice, never unnamed.
  assert([listed(knit_menu_apps(all, owners, itself.pid))
          isEqualToArray:(@[@"com.example.nameless", @"Raycast", @"Safari"])]);
  // A menu bar app is found through its window, even with no outfit on it:
  // turning everything off must not make it unreachable.
  knit_apps_set_all(false);
  assert([listed(knit_menu_apps(all, owners, itself.pid)) containsObject:@"Raycast"]);
  // Once its window closes, a choice made for it keeps it listed while it runs.
  knit_app_set_hidden("com.raycast.macos", false);
  assert([listed(knit_menu_apps(all, [NSSet set], itself.pid)) containsObject:@"Raycast"]);
  assert(![listed(knit_menu_apps(all, [NSSet set], itself.pid)) containsObject:@"Agent"]);
  knit_apps_set_all(true);
  assert(![listed(knit_menu_apps(all, [NSSet set], itself.pid)) containsObject:@"Raycast"]);
}

static void test_apps(KnitMenu* controller, NSMenu* menu) {
  KnitTestDefaults* defaults = [KnitTestDefaults standardUserDefaults];
  knit_apps_set_all(true);
  running_apps = [NSMutableArray arrayWithArray:@[
    fake_app(@"com.apple.Safari", @"Safari"), fake_app(@"com.figma.Desktop", @"Figma"),
    fake_app(@"com.apple.finder", @"finder")]];
  [controller rebuild:menu];
  assert([menu indexOfItemWithTitle:@"Apps"] == 8);   // directly under the outfits
  NSMenu* apps = submenu(menu, @"Apps");
  // Case-insensitive, localised order; every app starts on; nothing to turn on.
  assert([titles(apps) isEqualToArray:(@[@"Figma", @"finder", @"Safari", @"-",
                                          @"Turn On for All Apps", @"Turn Off for All Apps"])]);
  assert(apps_on(apps) == 3);
  assert(![apps itemWithTitle:@"Turn On for All Apps"].enabled);
  assert([apps itemWithTitle:@"Turn Off for All Apps"].enabled);
  check_actions(menu);

  filter_changes = 0;
  [controller toggleApp:[apps itemWithTitle:@"Safari"]];
  assert(knit_app_hidden("com.apple.Safari") && filter_changes == 1);
  assert(saved_on_by_default() && [saved_exceptions() isEqualToArray:@[@"com.apple.Safari"]]);
  [controller rebuild:menu];
  apps = submenu(menu, @"Apps");
  assert([apps itemWithTitle:@"Safari"].state == NSControlStateValueOff);
  assert(apps_on(apps) == 2);
  assert([apps itemWithTitle:@"Turn On for All Apps"].enabled);   // both now do something
  assert([apps itemWithTitle:@"Turn Off for All Apps"].enabled);
  check_actions(menu);

  // Turning it back on is the same click, and is saved the same way.
  [controller toggleApp:[apps itemWithTitle:@"Safari"]];
  assert(!knit_app_hidden("com.apple.Safari") && filter_changes == 2);
  assert([saved_exceptions() count] == 0);

  // All off: every app unticked, then pick the few that should keep theirs.
  [controller setAllApps:[apps itemWithTitle:@"Turn Off for All Apps"]];
  assert(filter_changes == 3 && !knit_apps_on_by_default() && !saved_on_by_default());
  [controller rebuild:menu];
  apps = submenu(menu, @"Apps");
  assert(apps_on(apps) == 0);
  assert([apps itemWithTitle:@"Turn On for All Apps"].enabled);
  assert(![apps itemWithTitle:@"Turn Off for All Apps"].enabled);
  check_actions(menu);
  [controller toggleApp:[apps itemWithTitle:@"Figma"]];
  assert(!knit_app_hidden("com.figma.Desktop") && knit_app_hidden("com.apple.Safari"));
  assert(!saved_on_by_default() && [saved_exceptions() isEqualToArray:@[@"com.figma.Desktop"]]);
  [controller rebuild:menu];
  apps = submenu(menu, @"Apps");
  assert(apps_on(apps) == 1 && [apps itemWithTitle:@"Figma"].state == NSControlStateValueOn);

  // Restored at launch, in both modes; anything malformed is ignored.
  knit_apps_set_all(true);
  knit_load_prefs();
  assert(!knit_apps_on_by_default() && !knit_app_hidden("com.figma.Desktop")
         && knit_app_hidden("com.apple.Safari"));

  filter_changes = 0;
  [controller setAllApps:[apps itemWithTitle:@"Turn On for All Apps"]];
  assert(knit_apps_on_by_default() && knit_app_exception_count() == 0 && filter_changes == 1);
  assert(saved_on_by_default() && [saved_exceptions() count] == 0);
  [controller setAllApps:[apps itemWithTitle:@"Turn On for All Apps"]];   // no change, no redraw
  assert(filter_changes == 1);

  [defaults setObject:@[@"com.apple.Safari", @42, @"", @"com.apple.Safari"] forKey:@"appExceptions"];
  knit_load_prefs();
  assert(knit_app_exception_count() == 1 && knit_app_hidden("com.apple.Safari"));
  [defaults setObject:@"not a list" forKey:@"appExceptions"];
  knit_load_prefs();
  assert(knit_app_exception_count() == 0 && !knit_app_hidden("com.apple.Safari"));

  running_apps = [NSMutableArray array];
  [controller rebuild:menu];
  assert([titles(submenu(menu, @"Apps")) isEqualToArray:(@[@"No Available Apps", @"-",
          @"Turn On for All Apps", @"Turn Off for All Apps"])]);
  knit_apps_set_all(true);
}

// Each app can follow everyone's outfit, wear its own, or go without.
static void test_app_outfits(KnitMenu* controller, NSMenu* menu) {
  KnitTestDefaults* d = [KnitTestDefaults standardUserDefaults];
  knit_apps_set_all(true);
  knit_app_outfits_clear();
  g_xmas_style = XMAS_ICE;
  running_apps = [NSMutableArray arrayWithArray:@[
    fake_app(@"com.figma.Desktop", @"Figma"), fake_app(@"com.anthropic.claudefordesktop", @"Claude")]];
  [controller rebuild:menu];
  NSMenu* figma = submenu(submenu(menu, @"Apps"), @"Figma");
  assert([titles(figma) isEqualToArray:(@[@"Same as Everyone", @"-", @"🧊 Ice", @"💡 Garland",
          @"🍪 Gingerbread", @"🍬 Candy Cane", @"-", @"No Outfit"])]);
  assert(checked_count(figma) == 1 && [figma itemWithTitle:@"Same as Everyone"].state == NSControlStateValueOn);
  check_actions(menu);

  // Its own outfit: saved by bundle identifier, and everyone else's is untouched.
  [controller chooseAppOutfit:[figma itemWithTitle:@"🍪 Gingerbread"]];
  assert(knit_app_outfit("com.figma.Desktop") == XMAS_GINGERBREAD && g_xmas_style == XMAS_ICE);
  assert([d.values[@"appOutfits"][@"com.figma.Desktop"] isEqualToString:@"gingerbread"]);
  [controller rebuild:menu];
  figma = submenu(submenu(menu, @"Apps"), @"Figma");
  assert(checked_count(figma) == 1 && [figma itemWithTitle:@"🍪 Gingerbread"].state == NSControlStateValueOn);
  assert([submenu(menu, @"Apps") itemWithTitle:@"Figma"].state == NSControlStateValueOn);

  // No Outfit hides the app's windows; picking an outfit brings them back.
  filter_changes = 0;
  [controller chooseAppOutfit:[figma itemWithTitle:@"No Outfit"]];
  assert(knit_app_hidden("com.figma.Desktop") && filter_changes == 1);
  [controller rebuild:menu];
  figma = submenu(submenu(menu, @"Apps"), @"Figma");
  assert(checked_count(figma) == 1 && [figma itemWithTitle:@"No Outfit"].state == NSControlStateValueOn);
  assert([submenu(menu, @"Apps") itemWithTitle:@"Figma"].state == NSControlStateValueOff);
  [controller chooseAppOutfit:[figma itemWithTitle:@"💡 Garland"]];
  assert(!knit_app_hidden("com.figma.Desktop") && filter_changes == 2);
  assert(knit_app_outfit("com.figma.Desktop") == XMAS_GARLAND);

  // Restored at launch; unknown outfits and malformed entries are skipped.
  knit_app_outfits_clear();
  knit_load_prefs();
  assert(knit_app_outfit("com.figma.Desktop") == XMAS_GARLAND);
  d.values[@"appOutfits"] = @{ @"com.figma.Desktop": @"tinsel",
                               @"com.anthropic.claudefordesktop": @"candy", @"com.example": @3 };
  knit_load_prefs();
  assert(knit_app_outfit("com.figma.Desktop") == -1 && knit_app_outfit_count() == 1);
  assert(knit_app_outfit("com.anthropic.claudefordesktop") == XMAS_CANDY);

  // Same as Everyone forgets the app's own outfit.
  [controller rebuild:menu];
  [controller chooseAppOutfit:[submenu(submenu(menu, @"Apps"), @"Claude") itemWithTitle:@"Same as Everyone"]];
  assert(knit_app_outfit_count() == 0 && [d.values[@"appOutfits"] count] == 0);
  running_apps = [NSMutableArray array];
}

int main(void) {
  @autoreleasepool {
    KnitTestDefaults* defaults = [KnitTestDefaults standardUserDefaults];
    KnitMenu* controller = [KnitMenu new];
    NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Test"];
    menu.autoenablesItems = NO;
    [controller rebuild:menu];
    NSArray* expected = @[@"Show Christmas Outfits", @"-", @"Outfit", @"🧊 Ice", @"💡 Garland",
                          @"🍪 Gingerbread", @"🍬 Candy Cane", @"-", @"Apps", @"Border Width",
                          @"Inactive Windows", @"-", @"Quit Window Xmas"];
    assert([titles(menu) isEqualToArray:expected]);
    check_actions(menu);

    // Outfits: exactly one ticked, Ice by default; a pick applies and is saved.
    assert(g_xmas_style == XMAS_ICE && [menu itemWithTitle:@"🧊 Ice"].state == NSControlStateValueOn);
    assert(checked_count(menu) == 1 + 1 + 1 + 1);   // master switch, outfit, width, inactive look
    [controller apply:[menu itemWithTitle:@"🍪 Gingerbread"]];
    assert(g_xmas_style == XMAS_GINGERBREAD);
    assert([[defaults stringForKey:@"outfit"] isEqualToString:@"gingerbread"]);
    [controller rebuild:menu];
    assert([menu itemWithTitle:@"🍪 Gingerbread"].state == NSControlStateValueOn);
    assert([menu itemWithTitle:@"🧊 Ice"].state == NSControlStateValueOff);
    g_xmas_style = XMAS_ICE;
    knit_load_prefs();                       // a restart brings the saved outfit back
    assert(g_xmas_style == XMAS_GINGERBREAD);
    [defaults setObject:@"tinsel" forKey:@"outfit"];   // unknown names change nothing
    knit_load_prefs();
    assert(g_xmas_style == XMAS_GINGERBREAD);
    [controller apply:[menu itemWithTitle:@"🧊 Ice"]];

    // The master switch pauses every outfit, and says so.
    [controller toggle:[menu itemAtIndex:0]];
    assert(!g_knit_on && ![defaults boolForKey:@"on"]);
    [controller toggle:[menu itemAtIndex:0]];
    assert(g_knit_on && [defaults boolForKey:@"on"]);

    NSMenu* widths = submenu(menu, @"Border Width");
    assert([widths itemWithTitle:@"Custom · 10 pt"].state == NSControlStateValueOn);
    assert([widths itemWithTitle:@"Regular · 14 pt"].state == NSControlStateValueOff);
    assert(checked_count(widths) == 1);
    // Every width, thinnest first, including the 8 pt option between Slim and Medium.
    NSMutableArray* widthTitles = [NSMutableArray array];
    for (NSMenuItem* item in widths.itemArray) if (!item.isSeparatorItem) [widthTitles addObject:item.title];
    assert([widthTitles isEqualToArray:(@[@"Slim · 6 pt", @"Narrow · 8 pt", @"Medium · 12 pt",
      @"Regular · 14 pt", @"Wide · 18 pt", @"Extra Wide · 28 pt", @"Custom · 10 pt"])]);
    [controller apply:[widths itemWithTitle:@"Narrow · 8 pt"]];
    assert(current_width == 8 && [defaults floatForKey:@"width"] == 8);
    [controller rebuild:menu];
    widths = submenu(menu, @"Border Width");
    assert([widths itemWithTitle:@"Narrow · 8 pt"].state == NSControlStateValueOn);
    assert(![widths itemWithTitle:@"Custom · 10 pt"] && checked_count(widths) == 1);
    current_width = 10;
    [controller rebuild:menu];

    test_listing();
    test_apps(controller, menu);
    test_app_outfits(controller, menu);
    puts("PASS: per-app switches and outfits: listing rules, sorted, truthful, persisted, reversible, all on and all off");
    // Inactive windows: one look ticked, the choice applies and is remembered,
    // and nothing is saved until someone picks one.
    assert(!defaults.values[@"inactive"]);
    NSMenu* inactive = submenu(menu, @"Inactive Windows");
    NSArray* looks = @[@"Full Colour", @"Dimmed", @"Grey"];
    assert(inactive.numberOfItems == (NSInteger)looks.count);
    for (NSInteger i = 0; i < inactive.numberOfItems; i++)
      assert([[inactive itemAtIndex:i].title isEqualToString:looks[i]]);
    assert(checked_count(inactive) == 1 && [inactive itemWithTitle:@"Full Colour"].state == NSControlStateValueOn);
    NSMenuItem* greyItem = [inactive itemWithTitle:@"Grey"];
    [controller apply:greyItem];
    assert(g_knit_grey == 1 && g_knit_dim == 0);
    assert([defaults.values[@"inactive"] isEqualToString:@"inactive=grey"]);
    [controller rebuild:menu];
    inactive = submenu(menu, @"Inactive Windows");
    assert(checked_count(inactive) == 1 && [inactive itemWithTitle:@"Grey"].state == NSControlStateValueOn);
    NSMenuItem* dimItem = [inactive itemWithTitle:@"Dimmed"];
    [controller apply:dimItem];
    assert(g_knit_grey == 0 && g_knit_dim == KNIT_INACTIVE_DIM);
    g_knit_dim = 0; g_knit_grey = 0;
    knit_load_prefs();                       // a restart brings the saved look back
    assert(g_knit_dim == KNIT_INACTIVE_DIM && g_knit_grey == 0);
    [controller apply:[inactive itemWithTitle:@"Full Colour"]];
    assert(g_knit_dim == 0 && g_knit_grey == 0);
    [defaults.values removeObjectForKey:@"inactive"];
    [controller rebuild:menu];

    puts("PASS: native menu structure, truthful state, outfit choice saved and restored, widths, inactive looks");
  }
  return 0;
}
