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
  // a question: two buttons, A the first, B the second
  const float bh = 48, bw = 220, by = cy + 18;
  const struct { const string* label; const char* key; float bx; u64 button; } bs[2] = {{&messageYesLabel, "{A}", x + w - 30 - 2 * bw - 16, B_A}, {&messageNoLabel, "{B}", x + w - 30 - bw, B_B}};
  for (auto& b : bs) {
    const bool held = touchHolding(b.bx, by, bw, bh);
    gfx::rect(b.bx, by, bw, bh, held ? col(C_ACCENT) : col(b.button == B_A ? C_SEL : C_BG), BTN_RADIUS, 1, col(b.button == B_A ? C_ACCENT : C_LINE));
    const string t = string(b.key) + " " + *b.label;
    glyphText(t, b.bx + (bw - glyphTextWidth(t, 20)) / 2, by + (bh - 20 * 1.25f) / 2, 20, col(C_TEXT));
    const u64 btn = b.button;
    addHit(b.bx, by, bw, bh, [btn] { touchPress |= btn; });
  }
}

static void drawToast() {
  if (!toastUntil) return;
  float w = glyphTextWidth(toastText, 20) + 36, h = 20 * LH + 20;
  float x = roundf((gfx::UI_W - w) / 2), y = gfx::UI_H - 28 - h;
  gfx::rect(x, y, w, h, col(C_PANEL, 0.96f), 8, 1, col(C_LINE));
  textMid(toastText, x + 18, y, h, 20, col(C_TEXT));
}

