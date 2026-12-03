// SW2 front ends (shared, included into each app's main.cpp): fades to and from black around starting and
// quitting a game, so the work in between (loading, saving the Quick-resume save, the screen changing) happens
// behind black instead of in view.
// The app calls: fadeThen(action) in place of quitting a game, fadeStart(action) in place of starting one;
// drawFade() last in each frame (over everything, toasts included); fadeStep() after the frame is shown;
// fadeBusy() to ignore input meanwhile.
// The app gives nowMs() and `running` (declared before this); it sets fadeOff to start and quit at once (tests),
// and may set fadeHold: while it says so, the screen stays black after the work (a game still booting towards the
// save state it will load). With fadeEarly set, fadeStart starts the game at once instead of after the fade: the
// screen as it was is kept and fades to black over the game while it boots (a slow start, as on SW2PS2). The start
// may return with the game still loading in the background (fadeLoading set; fadeLoadDone() when loaded): the
// screen stays black and input waits meanwhile, and whenStarted(f) holds what follows the start until then.
static std::function<void()> fadeAction;  // what happens once the screen is black
static double fadeOutStart = 0;
static bool fadeBlackShown = false;        // the last frame drawn was fully black
static double fadeInStart = 0;             // -1: start fading in with the next frame drawn
static const double FADE_OUT_MS = 1000, FADE_IN_MS = 500;
static bool fadeOff = false;
static std::function<bool()> fadeHold;
static bool fadeEarly = false;
static std::function<void()> fadeEarlyStart;  // the game start, once a copy of the screen has been kept
static bool fadeSnapTaken = false;
static bool fadeCover = false;                // the kept screen is drawn over the starting game while it fades
static bool fadeLoading = false;               // the game is still loading in the background
static std::function<void()> fadeLoaded;       // what follows the start, once the game has loaded
static float fadeShown = 0;                    // how dark drawFade made the last frame (1: black)
static bool fadeBusy() { return fadeAction != nullptr || fadeEarlyStart != nullptr || fadeLoading; }
// After a start: f now, or once the game has loaded (it checks `running`: the load may have failed).
static void whenStarted(std::function<void()> f) { if (fadeLoading) fadeLoaded = std::move(f); else f(); }
static void fadeLoadDone() {
  fadeLoading = false;
  if (!fadeLoaded) return;
  std::function<void()> f = std::move(fadeLoaded);
  fadeLoaded = nullptr;
  f();
}
// Fade the screen to black over a second, then do `then`, then fade back in.
static void fadeThen(std::function<void()> then) {
  if (fadeOff) { then(); return; }
  if (fadeBusy()) return;  // (one at a time)
  fadeAction = std::move(then);
  fadeOutStart = nowMs(); fadeBlackShown = false;
}
// Start a game behind a fade: as fadeThen, or with fadeEarly, at once with the old screen fading over it.
static void fadeStart(std::function<void()> start) {
  if (!fadeEarly || fadeOff) { fadeThen(std::move(start)); return; }
  if (fadeBusy()) return;
  fadeEarlyStart = std::move(start); fadeSnapTaken = false;  // (the next frame drawn is kept, then the game starts)
}
static float fadeEase(double t) { t = std::max(0.0, std::min(1.0, t)); return (float)(t * t * (3 - 2 * t)); }
static void drawFade() {
  const double t = nowMs();
  if (fadeEarlyStart && !fadeSnapTaken) fadeSnapTaken = true, gfx::snapshotTake();  // (the screen as it is)
  if (fadeCover && !gfx::snapshotDraw()) gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, 1});  // (kept copy lost: black)
  float a = 0;
  if (fadeAction) a = fadeEase((t - fadeOutStart) / FADE_OUT_MS);
  else if (fadeInStart < 0) { a = 1; if (!fadeLoading && !(fadeHold && fadeHold())) fadeInStart = t; }  // (black until ready)
  else if (fadeInStart > 0) {
    a = 1 - fadeEase((t - fadeInStart) / FADE_IN_MS);
    if (a <= 0) { fadeInStart = 0; a = 0; }
  }
  if (a > 0) gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, a});
  fadeShown = a;
  fadeBlackShown = fadeAction && a >= 1;
}
static void fadeStep() {
  if (fadeEarlyStart && fadeSnapTaken) {  // the old screen is kept: start the game, then fade the copy out over it
    std::function<void()> start = std::move(fadeEarlyStart);
    fadeEarlyStart = nullptr;
    fadeCover = true;
    start();  // (the screen shown stays as it was while the game loads, unless it loads in the background)
    if (!running && !fadeLoading) { fadeCover = false; gfx::snapshotFree(); return; }  // (it did not start: a message instead)
    fadeAction = [] {};
    fadeOutStart = nowMs(); fadeBlackShown = false;
    return;
  }
  if (!fadeAction || !fadeBlackShown) return;
  std::function<void()> then = std::move(fadeAction);
  fadeAction = nullptr;
  if (fadeCover) { fadeCover = false; gfx::snapshotFree(); }
  then();
  fadeInStart = -1;
}

// Menus (Settings, the in-game menu) fade in and out quickly: one screen's opacity, from when it opened or closed.
// open() and close() each take whether to fade (else at once); alpha() is its opacity now (0: not drawn).
static const double PANEL_FADE_MS = 60;
struct PanelFade {
  double openedAt = 0, closedAt = 0;
  bool shown = false;
  float alpha() const {
    const double t = nowMs();
    if (shown) return (float)std::min(1.0, (t - openedAt) / PANEL_FADE_MS);
    return closedAt ? (float)std::max(0.0, 1 - (t - closedAt) / PANEL_FADE_MS) : 0.0f;
  }
  void open(bool fade) {
    const float a = alpha();  // (reopened while fading out: on from there)
    shown = true; closedAt = 0;
    openedAt = fade ? nowMs() - a * PANEL_FADE_MS : nowMs() - PANEL_FADE_MS;
  }
  void close(bool fade) {
    const float a = alpha();
    shown = false;
    closedAt = fade && a > 0 ? nowMs() - (1 - a) * PANEL_FADE_MS : 0;
  }
};
