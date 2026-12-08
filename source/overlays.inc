// SW2 front ends (shared, included into each app's main.cpp): the message / question box and the toast.
static void drawMessage() {
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, gfx::Color{0, 0, 0, 0.75f});
  vector<string> lines = wrap(messageText, 700, 22);
  const float lh = 22 * 1.45f, w = 760, foot = messageAsk ? 64 : 18 * LH;
  const float h = 30 * 2 + lines.size() * lh + 18 + foot;
  float x = (gfx::UI_W - w) / 2, y = roundf((gfx::UI_H - h) / 2);
  gfx::rect(x, y, w, h, col(C_PANEL), 14, 1, col(C_LINE));
  float cy = y + 30;
  for (auto& l : lines) { textMid(l, x + 30, cy, lh, 22, col(C_TEXT)); cy += lh; }
  if (!messageAsk) {
    glyphText("Press {A} or {B} to continue", x + 30, cy + 18 - 2, 18, col(C_DIM));
    addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_A; });
    return;
  }
  // Choose with left/right and confirm with A; tapping a choice selects it.
  const float bh = 48, bw = 220, by = cy + 18;
  const string* labels[2] = {&messageYesLabel, &messageNoLabel};
  for (int i = 0; i < 2; ++i) {
    const float bx = x + w - 30 - (2 - i) * bw - (1 - i) * 16;
    const bool held = touchHolding(bx, by, bw, bh), selected = messageChoice == i;
    gfx::rect(bx, by, bw, bh, held ? col(C_ACCENT) : col(selected ? C_SEL : C_BG), BTN_RADIUS, selected ? 2 : 1, col(selected || held ? C_ACCENT : C_LINE));
    const string label = gfx::ellipsize(*labels[i], bw - 24, 20);
    buttonTextMid(label, bx + (bw - gfx::textWidth(label, 20)) / 2, by, bh, 20, col(held ? C_PANEL : C_TEXT));
    addHit(bx, by, bw, bh, [i] { messageChoice = i; touchPress |= B_A; });
  }
}

// Set by the app each frame: how far to lift toasts (above the cycle menu's bar, which is where they'd be).
static float toastRaise = 0;
static void drawToast() {
  if (!toastUntil) return;
  float w = glyphTextWidth(toastText, 20) + 36, h = 20 * LH + 20;
  float x = roundf((gfx::UI_W - w) / 2), y = gfx::UI_H - 28 - h - toastRaise;
  gfx::rect(x, y, w, h, col(C_PANEL, 0.96f), 8, 1, col(C_LINE));
  textMid(toastText, x + 18, y, h, 20, col(C_TEXT));
}

