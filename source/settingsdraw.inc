// SW2 front ends (shared, included into each app's main.cpp): drawing the Settings screen (its rows come from the app).
static void drawSettings() {
  // As wide as its tabs need (with their L / R caps), at least 640.
  const float padX = 20, padY = 18, winW = std::max(640.0f, equalTabsWidth(SETTINGS_CATS) + BACK_GAP + BACK_W + 2 * (SHOULDER_W + SHOULDER_GAP) + 2 * padX + 16), innerW = winW - 2 * padX;
  int n = (int)SETTINGS_ITEMS.size(), total = n + 1;
  // One size for every category (the largest, advanced shown); more rows than fit the screen scroll.
  int vis = std::max(5, std::min(std::max(total, settingsFixedRows()), (int)((gfx::UI_H * 0.94 - 36 - 50 - 14 - tabRowH() - 10) / SET_ROW_H)));
  if (!touchScrolled) {
    if (settingsIndex >= 0 && settingsIndex < settingsTop) settingsTop = settingsIndex;
    if (settingsIndex < 0) settingsTop = 0;
    if (settingsIndex >= settingsTop + vis) settingsTop = settingsIndex - vis + 1;
  }
  settingsTop = std::max(0, std::min(std::max(0, total - vis), settingsTop));
  float listW = innerW - 16, listH = vis * SET_ROW_H + 12;  // (scrollbar gutter always kept)
  float winH = padY * 2 + 34 + 12 + tabRowH() + 10 + listH;
  float x = (gfx::UI_W - winW) / 2, y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  float cx = x + padX, cy = y + padY;
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside the window: back to the game list
  addHit(x, y, winW, winH, [] {});
  panelHeader(cx, cy, "Settings", "for all games");

  cy += 34 + 12;
  drawTabBar(cx + SHOULDER_W + SHOULDER_GAP, cy, SETTINGS_CATS, settingsCat, settingsIndex < 0 && !settingsOnBack ? settingsCat : -1,
             [](int i) { if (i != settingsCat) { settingsCat = i; resetArmed = false; rebuildSettings(); settingsTop = 0; } settingsIndex = -1; settingsOnBack = false; }, false,
             tabRowTabsW(listW));
  drawTabBack(cx, listW - SHOULDER_GAP - SHOULDER_W, cy, settingsIndex < 0 && settingsOnBack, [] { touchPress |= B_B; });
  drawRowShoulders(cx, listW, cy, [](int d) { settingsStep(d); });
  cy += tabRowH() + 10;
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  addHit(cx, cy, listW, listH, nullptr, [total, vis](int rows) { settingsTop = std::max(0, std::min(std::max(0, total - vis), settingsTop + rows)); touchScrolled = true; });
  for (int k = 0; k < vis; k++) {
    int i = settingsTop + k;
    if (i >= total) break;
    bool active = i == settingsIndex || touchHolding(cx + 6, cy + 6 + k * SET_ROW_H, listW - 12, SET_ROW_H);
    float rx = cx + 6, ry = cy + 6 + k * SET_ROW_H, rw = listW - 12;
    if (active) { gfx::rect(rx, ry, rw, SET_ROW_H, col(C_SEL), 6); gfx::rect(rx, ry, 4, SET_ROW_H, col(C_ACCENT), 2); }
    // tap: select, then act (A); on a value, its left half goes back, its right half forward
    addHit(rx, ry, rw, SET_ROW_H, [i] { if (settingsIndex == i) touchPress |= B_A; else settingsIndex = i; });
    if (i < n) {
      vector<string> ch = SETTINGS_ITEMS[i].choices();
      if (!SETTINGS_ITEMS[i].set) {  // information only (Version)
        const string& v = ch[0];
        textMid(SETTINGS_ITEMS[i].label, rx + 16, ry, SET_ROW_H, rowText(), col(C_TEXT));
        textMid(v, rx + rw - 12 - gfx::textWidth(v, rowText()), ry, SET_ROW_H, rowText(), col(C_DIM));
        continue;
      }
      // the value at most 45% of the row (a long one, e.g. a download's progress and title, ends in "..."),
      // the label in what is left, so the two never overlap
      string val = ch[SETTINGS_ITEMS[i].get()];
      if (val.find('{') == string::npos) val = gfx::ellipsize(val, rw * 0.45f - 40, rowText());
      const float vw = valueBox(val, rx + rw - 12, ry, SET_ROW_H, rowText(), active);
      textMid(gfx::ellipsize(SETTINGS_ITEMS[i].label, rw - 12 - vw - 16 - 24, rowText()), rx + 16, ry, SET_ROW_H, rowText(), col(C_TEXT));
      if (ch.size() > 1) {
        addHit(rx + rw - 12 - vw - 10, ry, vw + 22, SET_ROW_H, [i] { settingsIndex = i; touchPress |= B_RIGHT; });  // a tap: the next choice (a cycle)
      }
    } else textMid("Back", rx + 16, ry, SET_ROW_H, rowText(), col(C_TEXT));
  }
  scrollbar(cx + listW + 8 - (barW() - 8) / 2, cy, listH, total, vis, settingsTop, &settingsTop);
}

