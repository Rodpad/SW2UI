// SW2 front ends (shared, included into each app's main.cpp): touch: taps, drags and the list / grid fling.
static void stopFling() { flingDrag = nullptr; flingV = 0; flingAcc = 0; gridFlingV = 0; }
static void touchUpdate() {
  static bool down = false, dragging = false;
  static float dragV = 0;  // the finger's speed (UI units a frame, smoothed)
  static float sx = 0, sy = 0, lx = 0, ly = 0, acc = 0;
  static int dragHit = -1;
  HidTouchScreenState st{};
  const bool now = hidGetTouchScreenStates(&st, 1) && st.count > 0;
  const float x = now ? st.touches[0].x * (float)gfx::UI_W / 1280.0f : lx, y = now ? st.touches[0].y * (float)gfx::UI_H / 720.0f : ly;
  // the topmost hit under a point that taps (or drags)
  auto hitAt = [](float px, float py, bool drag) { for (int i = (int)hits.size() - 1; i >= 0; i--) { const Hit& h = hits[i]; if ((drag ? (bool)h.drag || (bool)h.move : (bool)h.tap) && px >= h.x && px < h.x + h.w && py >= h.y && py < h.y + h.h) return i; } return -1; };
  touchIsDown = now; touchX = x; touchY = y;
  if (now && !down) { touchStartX = x; touchStartY = y; }
  touchDragging = dragging || (now && down && (fabsf(x - sx) >= 20 || fabsf(y - sy) >= 20));
  if (now && !down && debugLog) record("touch: down at panel %u, %u (UI %.0f, %.0f)", st.touches[0].x, st.touches[0].y, x, y);
  if (now && !down) { down = true; dragging = false; sx = lx = x; sy = ly = y; acc = 0; dragV = 0; stopFling(); dragHit = hitAt(x, y, true); }
  else if (now) {
    if (!dragging && dragHit >= 0 && dragHit < (int)hits.size() && hits[dragHit].move && (fabsf(x - sx) > 8 || fabsf(y - sy) > 8)) dragging = true;
    else if (!dragging && dragHit >= 0 && fabsf(y - sy) > 20) dragging = true;
    if (dragging && dragHit >= 0 && dragHit < (int)hits.size() && hits[dragHit].move) hits[dragHit].move(x - lx, y - ly);
    else if (dragging && dragHit >= 0 && dragHit < (int)hits.size()) {
      acc += y - ly;
      dragV = dragV * 0.5f + (y - ly) * 0.5f;
      const int rows = (int)(acc / ROW_H);
      if (rows) { acc -= rows * ROW_H; hits[dragHit].drag(-rows); }
    }
    lx = x; ly = y;
  } else if (down) {
    down = false;
    if (!dragging && fabsf(lx - sx) < 20 && fabsf(ly - sy) < 20) { const int i = hitAt(lx, ly, false); if (i >= 0) { tapThisFrame = true; auto f = hits[i].tap; f(); } }
    // a quick swipe of a list or the grid: it goes on, slowing (as on a phone)
    if (dragging && dragHit >= 0 && dragHit < (int)hits.size() && hits[dragHit].drag && fabsf(dragV) > 3) { flingDrag = hits[dragHit].drag; flingV = dragV * 1.5f; flingAcc = 0; }
  } else if (flingDrag) {
    flingAcc += flingV;
    const int rows = (int)(flingAcc / ROW_H);
    if (rows) { flingAcc -= rows * ROW_H; flingDrag(-rows); }
    flingV *= 0.965f;
    if (fabsf(flingV) < 0.6f) stopFling();
  }
}
