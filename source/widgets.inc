// SW2 front ends (shared, included into each app's main.cpp): drawing helpers, tabs, shoulder badges, the Back button and the footer's buttons.
/* ---------------- Drawing helpers ---------------- */
static const float LH = 1.15f;  // CSS "normal" line height, approximately
// Text vertically centred in a box.
// Button names in text: "{A}" "{B}" "{X}" "{Y}" are drawn as the letter, or -- while a single Joy-Con
// is connected, whose buttons have no letters that match -- as the position glyph Nintendo and Steam
// use: four dots in a diamond, the one to press filled (A right, B bottom, X top, Y left).
static bool singleJoyConConnected = false;  // updated each frame (main loop)
static int glyphToken(const string& s, size_t i) {  // 0-3 for {A} {B} {X} {Y} at i, else -1
  if (i + 2 >= s.size() || s[i] != '{' || s[i + 2] != '}') return -1;
  const char* k = strchr("ABXY", s[i + 1]);
  return k && s[i + 1] ? (int)(k - "ABXY") : -1;
}
static float glyphWidth(float size) { return size * 1.15f; }
static void drawFaceGlyph(int which, float x, float y, float size, Color c) {  // in a size x size box
  const float r = size * 0.17f, d = size * 0.31f, cx = x + glyphWidth(size) / 2, cy = y + size * 0.62f;
  static const float DX[4] = {1, 0, 0, -1}, DY[4] = {0, 1, -1, 0};  // A right, B bottom, X top, Y left
  for (int k = 0; k < 4; k++) {
    const float px = cx + DX[k] * d - r, py = cy + DY[k] * d - r;
    if (k == which) gfx::rect(px, py, r * 2, r * 2, c, r);
    else gfx::rect(px, py, r * 2, r * 2, Color{0, 0, 0, 0}, r, std::max(1.0f, size * 0.07f), c);
  }
}
static float glyphTextWidth(const string& s, float size, gfx::Font f = gfx::REGULAR) {
  if (s.find('{') == string::npos) return gfx::textWidth(s, size, f);
  float w = 0; string run;
  for (size_t i = 0; i < s.size(); i++) {
    const int g = glyphToken(s, i);
    if (g < 0) { run += s[i]; continue; }
    w += gfx::textWidth(run, size, f); run.clear();
    w += singleJoyConConnected ? glyphWidth(size) : gfx::textWidth(string(1, "ABXY"[g]), size, f);
    i += 2;
  }
  return w + gfx::textWidth(run, size, f);
}
static float glyphText(const string& s, float x, float y, float size, Color c, gfx::Font f = gfx::REGULAR) {
  if (s.find('{') == string::npos) return gfx::text(s, x, y, size, c, f);
  float x0 = x; string run;
  auto flush = [&]() { if (!run.empty()) { gfx::text(run, x, y, size, c, f); x += gfx::textWidth(run, size, f); run.clear(); } };
  for (size_t i = 0; i < s.size(); i++) {
    const int g = glyphToken(s, i);
    if (g < 0) { run += s[i]; continue; }
    flush();
    if (singleJoyConConnected) { drawFaceGlyph(g, x, y, size, c); x += glyphWidth(size); }
    else { const string l(1, "ABXY"[g]); gfx::text(l, x, y, size, c, f); x += gfx::textWidth(l, size, f); }
    i += 2;
  }
  flush();
  return x - x0;
}
static float textMid(const string& s, float x, float y, float h, float size, Color c, gfx::Font f = gfx::REGULAR) {
  return glyphText(s, x, y + (h - size * 1.25f) / 2, size, c, f);
}
// Align the label's capital height with the centre of its controller badge. Using a fixed
// reference glyph keeps a consistent baseline for labels with lowercase and descenders.
static float buttonTextMid(const string& s, float x, float y, float h, float size, Color c) {
  float x0, y0, x1, y1;
  gfx::textInk("H", size, gfx::REGULAR, x0, y0, x1, y1);
  return glyphText(s, x, y + h / 2 - (y0 + y1) / 2, size, c);
}
// A button's letter or symbol (A, -, +, LS, x, F...): its ink centred on (mx, my), not its font box (a capital
// has empty room on its right and none below; a minus sign sits at a letter's middle height, not the box's).
static void inkMid(const string& s, float mx, float my, float size, Color c, gfx::Font f = gfx::REGULAR) {
  gfx::textCentered(s, mx, my, size, c, f);  // (in whole screen pixels)
}
// "< value >" selector, right-aligned at xr; returns its width.
static float valueBox(const string& t, float xr, float y, float h, float size, bool active) {
  Color c = col(active ? C_TEXT : C_DIM);
  float wl = gfx::textWidth("<", size, gfx::BOLD), wt = glyphTextWidth(t, size), wr = gfx::textWidth(">", size, gfx::BOLD);
  float total = wl + 10 + wt + 10 + wr, x = xr - total;
  textMid("<", x, y, h, size, c, gfx::BOLD);
  textMid(t, x + wl + 10, y, h, size, c);
  textMid(">", x + wl + 10 + wt + 10, y, h, size, c, gfx::BOLD);
  return total;
}
static vector<string> wrap(const string& text, float width, float size, gfx::Font f = gfx::REGULAR) {
  vector<string> out;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t e = text.find('\n', pos); if (e == string::npos) e = text.size();
    string para = text.substr(pos, e - pos), line;
    size_t i = 0;
    // Keep leading spaces (indented lines in messages).
    while (i < para.size() && para[i] == ' ') { line += ' '; i++; }
    string lead = line;
    while (i <= para.size()) {
      size_t sp = para.find(' ', i); if (sp == string::npos) sp = para.size();
      string word = para.substr(i, sp - i);
      string next = line.size() > lead.size() ? line + " " + word : line + word;
      if (line.size() > lead.size() && gfx::textWidth(next, size, f) > width) { out.push_back(line); line = word; }
      else line = next;
      i = sp + 1;
    }
    out.push_back(line);
    pos = e + 1;
  }
  return out;
}
static void panelHeader(float x, float y, const string& title, const string& note) {
  gfx::rect(x, y + 4, 10, 26, col(C_ACCENT), 2);
  float w = textMid(title, x + 20, y, 34, 26, col(C_TEXT), gfx::BOLD);
  if (!note.empty()) textMid(note, x + 20 + w + 12, y + 3, 34, 16, col(C_DIM));
}
static void scrollbar(float x, float y, float h, int total, int vis, int topIndex, int* topRef = nullptr) {
  if (total <= vis) return;
  const float bw = barW();
  gfx::rect(x, y, bw, h, col(C_LINE), bw / 2);
  float th = std::max(24.0f, roundf(h * vis / total));
  gfx::rect(x, y + roundf((h - th) * topIndex / (total - vis)), bw, th, col(C_DIM), bw / 2);
  if (topRef) addHit(x - 10, y, bw + 20, h, nullptr, [topRef, total, vis](int rows) {  // drag the thumb: the page follows
    *topRef = std::max(0, std::min(total - vis, *topRef - rows * std::max(1, total / std::max(1, vis))));
    touchScrolled = true;
  });
}

/* ---------------- Screens ---------------- */
static const float BTN_TEXT = 20, TAB_TEXT = 19;  // button and tab labels
static const float LIST_HEAD = 26;  // column headings above the game list
// A row of tabs with small L / R shoulder-button caps either side: L and R cycle them.
static float tabWidth(const string& label) { return roundf(gfx::textWidth(label, TAB_TEXT) + 44); }
static float equalTabsWidth(const vector<string>& labels) {  // equal tabs, each as wide as the widest needs
  float w = 0; for (auto& l : labels) w = std::max(w, tabWidth(l));
  return w * labels.size() + 8 * (labels.size() - 1);
}
static float tabsWidth(const vector<string>& labels) { float w = 0; for (auto& l : labels) w += tabWidth(l) + 8; return w - 8; }
// A shoulder button's badge (the L / R tab markers): filled as the footer's button icons, fully round on its
// outer side (the button's top corner) and nearly square on the side facing the tabs; L rounded on the left, R on
// the right. Its letters centred on their ink, a unit toward the squared side, where the shape's weight is.
static const float SHOULDER_W = 28, SHOULDER_GAP = 10;
static void drawShoulder(const char* label, float bx, float cy, bool left) {
  bx = roundf(bx);
  const float h = 22, w = SHOULDER_W, by = roundf(cy + (tabH() - h) / 2);
  gfx::rect(bx, by, w, h, keyFillOf(-1), h / 2);                                // round all round,
  gfx::rect(left ? bx + w / 2 : bx, by, w / 2, h, keyFillOf(-1), 3);            // then squared on the inner side
  inkMid(label, bx + w / 2 + (left ? 1.0f : -1.0f), by + h / 2, label[1] ? 12 : 14, keyInkOf(-1), gfx::BOLD);
}
static void drawTabBar(float cx, float cy, const vector<string>& labels, int sel, int focusTab, std::function<void(int)> onTab = nullptr, bool caps = true, float fillW = 0) {  // focusTab: the tab the cursor is on, -1 none; fillW: equal tabs across this width
  cx = roundf(cx); cy = roundf(cy);  // whole pixels: a 1 px border at a fractional x can vanish
  auto cap = [&](const char* label, float bx, bool left) { drawShoulder(label, bx, cy, left); };
  if (caps) cap(singleJoyConConnected ? "SL" : "L", cx, true);
  float tx = caps ? cx + 28 + 10 : cx;
  for (size_t i = 0; i < labels.size(); i++) {
    bool on = (int)i == sel, focus = (int)i == focusTab;
    float w = fillW > 0 ? roundf((fillW - 8 * (labels.size() - 1)) / labels.size()) : tabWidth(labels[i]);
    if (onTab && touchHolding(tx, cy - 6, w + 8, tabH() + 12)) focus = true;  // lit while the finger is on it
    gfx::rect(tx, cy, w, tabH(), focus ? col(C_SEL) : on ? col(C_LINE) : Color{0, 0, 0, 0}, BTN_RADIUS, 1, col(focus ? C_ACCENT : C_LINE));
    buttonTextMid(labels[i], tx + (w - gfx::textWidth(labels[i], TAB_TEXT)) / 2, cy, tabH(), TAB_TEXT, col(on ? C_TEXT : C_DIM));
    if (onTab) addHit(tx, cy - 6, w + 8, tabH() + 12, [onTab, i] { onTab((int)i); });
    tx += w + 8;
  }
  if (caps && !singleJoyConConnected) cap("R", tx + 2, false);  // (a single Joy-Con's SR pages instead)
  if (onTab && caps) {  // the L / R caps: previous / next (a single Joy-Con's SL: next, round)
    const int n = (int)labels.size(), back = singleJoyConConnected ? 1 : n - 1;
    addHit(cx - 6, cy - 6, 40, tabH() + 12, [onTab, sel, n, back] { onTab((sel + back) % n); });
    if (!singleJoyConConnected) addHit(tx - 4, cy - 6, 40, tabH() + 12, [onTab, sel, n] { onTab((sel + 1) % n); });
  }
}
// A tab row's Back button (Settings, the in-game menu): after a divider at the row's right end.
static const float BACK_W = 132, BACK_GAP = 12;  // (BACK_GAP: from the last tab; no divider)
// The Back button at a tab row's right end (before its R badge): the B button's icon, as in the footer, and Back.
static bool drawTabBack(float rowX, float rowW, float cy, bool focus, std::function<void()> tap) {
  const float bx = rowX + rowW - BACK_W;
  const bool held = touchHolding(bx, cy - 6, BACK_W, tabH() + 12), lit = focus || held;
  gfx::rect(bx, cy, BACK_W, tabH(), held ? col(C_ACCENT, 0.35f) : focus ? col(C_SEL) : Color{0, 0, 0, 0}, BTN_RADIUS, 1, col(lit ? C_ACCENT : C_LINE));
  const float kw = 26, lw = gfx::textWidth("Back", TAB_TEXT), kx = roundf(bx + (BACK_W - (kw + 8 + lw)) / 2), ky = roundf(cy + (tabH() - kw) / 2);
  const Color fill = keyFillOf(1), ink = keyInkOf(1);  // (the theme's B colours, as in the footer)
  if (singleJoyConConnected) { gfx::rect(kx, ky, kw, kw, fill, kw / 2); drawFaceGlyph(1, kx + (kw - glyphWidth(17)) / 2, ky + (kw - 17 * 1.25f) / 2, 17, ink); }
  else gfx::badge("B", kx, ky, kw, kw, kw / 2, fill, 15, ink, gfx::BOLD);
  buttonTextMid("Back", kx + kw + 8, cy, tabH(), TAB_TEXT, col(lit ? C_TEXT : C_DIM));
  addHit(bx, cy - 6, BACK_W, tabH() + 12, tap);
  return held;
}
// L / R through a tab row with a Back button: the tabs, then Back, and round again (Back is only highlighted).
static void settingsStep(int d) {
  const int n = (int)SETTINGS_CATS.size(), pos = settingsOnBack ? n : settingsCat, to = (pos + d + n + 1) % (n + 1);
  if (to == n) { settingsOnBack = true; settingsIndex = -1; return; }
  settingsOnBack = false; settingsCat = to; resetArmed = false; rebuildSettings(); if (settingsIndex >= 0) settingsIndex = 0; settingsTop = 0;
}
static void openMenu();
static void menuStep(int d) {
  const int n = (int)MENU_CATS.size(), pos = menuOnBack ? n : menuCat, to = (pos + d + n + 1) % (n + 1);
  if (to == n) { menuOnBack = true; menuIndex = -1; return; }
  menuOnBack = false; menuCat = to; const bool onTabs = menuIndex < 0; openMenu(); if (onTabs) menuIndex = -1;
}
// A tab row with a Back button: [L] tabs [Back] [R]. The L and R badges also step (tapped).
static float tabRowTabsW(float rowW) { return rowW - (SHOULDER_W + SHOULDER_GAP) - BACK_GAP - BACK_W - (SHOULDER_GAP + SHOULDER_W); }
static void drawRowShoulders(float rowX, float rowW, float cy, std::function<void(int)> step) {
  drawShoulder(singleJoyConConnected ? "SL" : "L", rowX, cy, true);
  drawShoulder(singleJoyConConnected ? "SR" : "R", rowX + rowW - SHOULDER_W, cy, false);
  addHit(rowX - 6, cy - 6, SHOULDER_W + 12, tabH() + 12, [step] { step(-1); });
  addHit(rowX + rowW - SHOULDER_W - 6, cy - 6, SHOULDER_W + 12, tabH() + 12, [step] { step(1); });
}
// Game rows that fit: the screen less the window's padding, the header row, the column headings,
// the footer and the list's own padding.
static const float SCREEN_MARGIN = 24;  // the game list's window fills the screen but for this margin
static int maxRows() { return std::max(3, (int)((gfx::UI_H - 2 * SCREEN_MARGIN - 36 - tabRowH() - 10 - LIST_HEAD - 12 - (btnH() + 14) - 12) / ROW_H)); }

// The game list: title; tabs | search field, sort (what you see); the list; a footer of button
// legends (what you do), each also a touch button. Every control keeps one size and place.
static const float BUB = 18;  // header controls' text
static const float SEARCH_MIN = 240;  // the search field: at least this, otherwise the room left in the header row
static float sortWidth() {
  float w = 0;
  for (auto& l : ROM_SORT_LABELS) w = std::max(w, gfx::textWidth("Sort: " + l, BUB));
  return roundf(w + 40);
}
struct Legend { const char* key; string label; std::function<void()> tap; bool lit; };
// A theme with very thick borders (Retro Red): extra room, in UI units, inside each footer button (borders are
// drawn inward) and between them, so the borders do not crowd the labels or each other. 0 for the others.
static float thickPad() { return gfx::borderScale > 2 ? roundf(2 * (gfx::borderScale - 1)) : 0; }
static float legendWidth(const vector<string>& labels) {  // the widest of a legend's labels, with its badge
  float w = 0; for (auto& l : labels) w = std::max(w, gfx::textWidth(l, BTN_TEXT));
  return roundf(30 + 10 + w + 28 + 2 * thickPad());
}
// The footer's buttons, left to right, by their action (pressFooter): Play 0, Favourite 1, Settings 3,
// Search 2, Refresh 4, Sort 7, View 9, Exit 5.
static const int FOOT_IDS[8] = {0, 1, 3, 2, 4, 7, 9, 5};
static const int FOOT_N = 8, FOOT_EXIT = 7;  // (Exit's place)
static vector<float> footerWidths(float room = 1e9f) {  // every footer button one width: the longest label's, or less to fit the row
  const float natural = legendWidth({"Play", "Favourite", "Search", "Settings", "Refresh", "Sort", "View", "Exit", "Confirm exit"});
  return vector<float>(FOOT_N, std::min(natural, floorf((room - (FOOT_N + 1) * (6 + thickPad())) / FOOT_N)));
}
// The four views in turn (View, the right stick press): list or grid, each with or without the details panel.
static void cycleView() {
  static const struct { bool grid, panel; const char* name; } VIEWS[4] = {
      {false, true, "List & details"}, {false, false, "List"}, {true, true, "Grid & details"}, {true, false, "Grid"}};
  int at = 0;
  for (int i = 0; i < 4; i++) if (VIEWS[i].grid == gridView && VIEWS[i].panel == detailsPanel) at = i;
  const auto& v = VIEWS[(at + 1) % 4];
  gridView = v.grid; detailsPanel = v.panel; touchScrolled = false;
  saveSettings(); showToast(v.name);
}
static float bioScroll = 0, bioScrollMax = 0, artYaw = 0, artPitch = 0;  // the panel: description scroll, the box's turn (by touch)
static double artSince = 0;  // when this game was highlighted (the box's swing starts from the centre)
static float artStickX = 0, artStickY = 0;  // the right stick, -1 to 1 (the app sets it each frame): left-right turns the box
static double artTouchedAt = 0;  // the last time a finger turned the box (let go: it eases back)
static string artPanelGame;
