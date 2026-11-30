// SW2 front ends (shared, included into each app's main.cpp): opening a game that has save states.
// Play on such a game asks first: continue from a save state (the newest, or another with Left / Right), start
// without one, or manage them (delete one, or all). With Auto-load save state on, the game starts at once (from
// its newest state, as before).
// The app gives: stateBaseFor(rom) (its state files' path without ".state"), startGame(), loadState(), stateSlot,
// SLOT_COUNT, autoLoadState, running.
struct StateSlot { int n = 0; double t = 0; };  // a slot with a state, and when it was saved (ms)
static Rom stateRom;                  // the game being asked about
static vector<StateSlot> stateSlots;  // its states, newest first
static int stateRow = 0, statePick = 0;  // the highlighted row; which state Continue loads (in stateSlots)
static bool stateManage = false;      // the list of states to delete
static int stateArmed = -1;           // a delete row pressed once (press again to delete)
static string stateFile(const string& base, int n) { return base + (n == 1 ? ".state" : ".state" + std::to_string(n)); }
static gfx::Image* statePreview = nullptr;
static string statePreviewPath;
static void clearStatePreview() { gfx::imageDestroy(statePreview); statePreview = nullptr; statePreviewPath.clear(); }
static void showStatePreview(const string& path) {
  if (path == statePreviewPath) return;
  clearStatePreview(); statePreviewPath = path;
  int w = 0, h = 0, n = 0;
  unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &n, 4);
  if (pixels && w > 0 && h > 0 && w <= 1920 && h <= 1080)
    statePreview = gfx::imageCreateSmooth(w, h, (const uint32_t*)pixels);
  if (pixels) stbi_image_free(pixels);
}
static vector<StateSlot> readStateSlots(const Rom& rom) {
  vector<StateSlot> out;
  const string base = stateBaseFor(rom);
  string t; Json j;
  const bool haveTimes = readText(base + ".slots.json", t) && Json::parse(t, j) && j.type == Json::OBJ;
  for (int n = 1; n <= SLOT_COUNT; n++) {
    if (!exists(stateFile(base, n))) continue;
    StateSlot s; s.n = n;
    if (haveTimes) if (const Json* v = j.get(std::to_string(n))) if (v->isNum()) s.t = v->n;
    if (s.t <= 0) { struct stat st; if (stat(stateFile(base, n).c_str(), &st) == 0) s.t = (double)st.st_mtime * 1000; }
    out.push_back(s);
  }
  std::sort(out.begin(), out.end(), [](const StateSlot& a, const StateSlot& b) { return a.t > b.t; });
  return out;
}
static string stateWhen(double ms) {  // "14:02" today, else "28/11 14:02"
  if (ms <= 0) return "";
  time_t s = (time_t)(ms / 1000), nowT = time(nullptr);
  struct tm d = *localtime(&s), today = *localtime(&nowT);
  char buf[40];
  if (d.tm_year == today.tm_year && d.tm_yday == today.tm_yday) snprintf(buf, sizeof buf, "today %02d:%02d", d.tm_hour, d.tm_min);
  else snprintf(buf, sizeof buf, "%02d/%02d/%04d %02d:%02d", d.tm_mday, d.tm_mon + 1, d.tm_year + 1900, d.tm_hour, d.tm_min);
  return buf;
}
static string stateName(const StateSlot& s) { const string w = stateWhen(s.t); return "Slot " + std::to_string(s.n) + (w.empty() ? "" : "  ·  " + w); }
static void deleteStates(const Rom& rom, int n) {  // one slot, or every one (n = 0)
  const string base = stateBaseFor(rom);
  string t; Json j;
  const bool haveTimes = readText(base + ".slots.json", t) && Json::parse(t, j) && j.type == Json::OBJ;
  for (int k = 1; k <= SLOT_COUNT; k++) {
    if (n && k != n) continue;
    remove(stateFile(base, k).c_str());
    remove((stateFile(base, k) + ".png").c_str());
    if (haveTimes) { auto& o = j.o; o.erase(std::remove_if(o.begin(), o.end(), [k](const std::pair<string, Json>& p) { return p.first == std::to_string(k); }), o.end()); }
  }
  if (!n) remove((base + ".slots.json").c_str());
  else if (haveTimes) writeText(base + ".slots.json", j.dump());
}
// Play: asks first when the game has save states (and Auto-load save state is off).
static void playGame(const Rom& rom) {
  clearStatePreview();
  vector<StateSlot> slots = autoLoadState ? vector<StateSlot>() : readStateSlots(rom);
  if (slots.empty()) { startGame(rom); return; }
  stateRom = rom; stateSlots = slots; stateRow = 0; statePick = 0; stateManage = false; stateArmed = -1;
  mode = "continue";
}
static void continueFrom(int slot) {
  const Rom rom = stateRom;
  clearStatePreview();
  mode = "browser";
  startGame(rom);
  if (running && slot) { stateSlot = slot; loadState(false, slot); }
}
// The rows: Continue, Start without a save state, Manage save states; managing: each state, Delete all, Back.
static void openContinueStateSlots();
static int stateRows() { return stateManage ? (int)stateSlots.size() + 2 : 3; }
static void stateActivate(int row) {
  if (!stateManage) {
    if (row == 0) openContinueStateSlots();
    else if (row == 1) continueFrom(0);
    else { stateManage = true; stateRow = 0; stateArmed = -1; }
    return;
  }
  const int n = (int)stateSlots.size();
  if (row == n + 1) { stateManage = false; stateRow = 2; stateArmed = -1; return; }  // Back
  if (stateArmed != row) { stateArmed = row; return; }  // (press again to delete)
  if (row == n) { deleteStates(stateRom, 0); showToast("All save states deleted"); }
  else { deleteStates(stateRom, stateSlots[row].n); showToast("Slot " + std::to_string(stateSlots[row].n) + " deleted"); }
  stateSlots = readStateSlots(stateRom); stateArmed = -1; statePick = 0;
  if (stateSlots.empty()) { clearStatePreview(); mode = "browser"; return; }  // (none left: Play starts the game straight away)
  stateRow = std::min(stateRow, stateRows() - 1);
}
static void drawContinue() {
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, Color{0, 0, 0, 0.55f});
  const float rowH = touchControls ? 64 : 44, padX = 20, padY = 18, winW = stateManage ? 860 : 620;
  const int rows = stateRows();
  const float listH = rows * rowH + 12, panelH = stateManage ? std::max(listH, 164.0f) : listH, winH = padY * 2 + 34 + 12 + panelH;
  const float x = roundf((gfx::UI_W - winW) / 2), y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: back
  addHit(x, y, winW, winH, [] {});
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, gfx::ellipsize(displayName(stateRom.name), winW - 2 * padX - 260, 22), stateManage ? "{A}: delete   {B}: back" : "{A}: choose   {B}: back");
  cy += 34 + 12;
  const float listW = winW - 2 * padX - (stateManage ? 270 : 0);
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  if (stateManage) {
    const float px = cx + listW + 16, py = cy, pw = 254, ph = 143;
    gfx::rect(px, py, pw, ph, col(C_BG), 6, 1, col(C_LINE));
    const int previewSlot = stateRow < (int)stateSlots.size() ? stateSlots[stateRow].n : 0;
    if (previewSlot) showStatePreview(stateFile(stateBaseFor(stateRom), previewSlot) + ".png");
    else clearStatePreview();
    if (statePreview) gfx::imageDraw(statePreview, px + 2, py + 2, pw - 4, ph - 4);
    else { const string label = "No preview"; textMid(label, px + (pw - gfx::textWidth(label, 18)) / 2, py, ph, 18, col(C_DIM)); }
  } else clearStatePreview();
  const float ts = touchControls ? 22 : 19;
  for (int i = 0; i < rows; i++) {
    const float rx = cx + 6, ry = cy + 6 + i * rowH, rw = listW - 12;
    const bool active = i == stateRow || touchHolding(rx, ry, rw, rowH);
    if (active) { gfx::rect(rx, ry, rw, rowH, col(C_SEL), 6); gfx::rect(rx, ry, 4, rowH, col(C_ACCENT), 2); }
    addHit(rx, ry, rw, rowH, [i] { if (stateRow == i) stateActivate(i); else { stateRow = i; stateArmed = -1; } });
    string label, value; Color c = col(C_TEXT); bool danger = false;
    if (!stateManage) {
      if (i == 0) {
        label = "Continue from save state"; c = col(C_ACCENT);
      } else if (i == 1) label = "Start without a save state";
      else { label = "Manage save states"; value = std::to_string(stateSlots.size()) + (stateSlots.size() == 1 ? " state" : " states"); }
    } else {
      const int n = (int)stateSlots.size();
      if (i < n) { label = stateName(stateSlots[i]); value = stateArmed == i ? "Press {A} again to delete" : "Delete"; danger = stateArmed == i; }
      else if (i == n) { label = "Delete all save states"; value = stateArmed == i ? "Press {A} again to delete all" : ""; danger = true; }
      else label = "Back";
    }
    const float valueWidth = value.empty() ? 0 : glyphTextWidth(value, ts - 2) + 16;
    textMid(gfx::ellipsize(label, std::max(0.0f, rw - 32 - valueWidth), ts), rx + 16, ry, rowH, ts, danger && stateArmed == i ? col(C_ACCENT) : c, i == 0 && !stateManage ? gfx::BOLD : gfx::REGULAR);
    if (!value.empty()) {
      const float vw = glyphTextWidth(value, ts - 2);
      glyphText(value, rx + rw - 16 - vw, ry + (rowH - (ts - 2) * 1.25f) / 2, ts - 2, col(stateArmed == i ? C_ACCENT : C_DIM));
    }
  }
}
// Input on the save-state question (the app calls it for mode "continue").
static void continueInput(bool up, bool down, u64 pressed) {
  const int rows = stateRows();
  if (up) { stateRow = (stateRow - 1 + rows) % rows; stateArmed = -1; }
  if (down) { stateRow = (stateRow + 1) % rows; stateArmed = -1; }
  if (pressed & B_A) stateActivate(stateRow);
  else if (pressed & B_B) { if (stateManage) { stateManage = false; stateRow = 2; stateArmed = -1; } else { clearStatePreview(); mode = "browser"; } }
}

// In-game save and load browsers. A new save uses the first available slot.
struct StateBrowserRow { int slot; bool isNew; string label; };
static int stateSlotPick = 0;
static bool stateBrowserSaving = false, stateBrowserFromContinue = false;
static vector<StateBrowserRow> stateBrowserRows;
static vector<gfx::Image*> stateBrowserImages;
static void clearStateBrowserImages() {
  for (gfx::Image* img : stateBrowserImages) gfx::imageDestroy(img);
  stateBrowserImages.clear();
}
static string stateBrowserPath(int n) {
  return stateBrowserFromContinue ? stateFile(stateBaseFor(stateRom), n) : statePath(n);
}
static void openStateBrowser(bool saving, bool fromContinue) {
  stateBrowserFromContinue = fromContinue; stateBrowserSaving = saving; stateBrowserRows.clear(); clearStateBrowserImages();
  int empty = 0;
  for (int n = 1; n <= SLOT_COUNT; ++n) {
    if (fromContinue) {
      for (const StateSlot& slot : stateSlots) if (slot.n == n) { stateBrowserRows.push_back({n, false, stateName(slot)}); break; }
    } else if (exists(statePath(n))) stateBrowserRows.push_back({n, false, "Slot " + slotLabel(n)});
    else if (!empty) empty = n;
  }
  if (saving && empty) stateBrowserRows.push_back({empty, true, "New save state"});
  for (const auto& row : stateBrowserRows) {
    gfx::Image* img = nullptr;
    if (!row.isNew) {
      int w = 0, h = 0, components = 0;
      unsigned char* pixels = stbi_load((stateBrowserPath(row.slot) + ".png").c_str(), &w, &h, &components, 4);
      if (pixels && w > 0 && h > 0 && w <= 1920 && h <= 1080) img = gfx::imageCreateSmooth(w, h, (const uint32_t*)pixels);
      if (pixels) stbi_image_free(pixels);
    }
    stateBrowserImages.push_back(img);
  }
  stateSlotPick = saving && empty ? (int)stateBrowserRows.size() - 1 : 0;
  {
    double newest = -1;
    for (int i = 0; i < (int)stateBrowserRows.size(); ++i) {
      if (stateBrowserRows[i].isNew) continue;
      const int n = stateBrowserRows[i].slot;
      double t = 0;
      if (fromContinue) { for (const StateSlot& slot : stateSlots) if (slot.n == n) { t = slot.t; break; } }
      else { t = slotTime(n); if (t <= 0) { struct stat st; if (stat(statePath(n).c_str(), &st) == 0) t = (double)st.st_mtime * 1000; } }
      if (t > newest) { newest = t; stateSlotPick = i; }
    }
  }
  clearStatePreview(); mode = "stateslots";
}
static void openStateSlots(bool saving) { openStateBrowser(saving, false); }
static void openContinueStateSlots() { openStateBrowser(false, true); }
static void stateBrowserBack() { clearStateBrowserImages(); mode = stateBrowserFromContinue ? "continue" : "menu"; }
static void activateStateSlot() {
  if (stateSlotPick < 0) { stateBrowserBack(); return; }
  if (stateBrowserRows.empty()) return;
  const StateBrowserRow row = stateBrowserRows[stateSlotPick];
  if (!stateBrowserSaving) {
    clearStateBrowserImages();
    if (stateBrowserFromContinue) { continueFrom(row.slot); return; }
    stateSlot = row.slot; closeMenu(); loadState(false, row.slot); return;
  }
  if (row.isNew) { stateSlot = row.slot; clearStateBrowserImages(); saveState(); closeMenu(); return; }
  showQuestion("Replace the save state in slot " + std::to_string(row.slot) + "?", "Replace", "Cancel",
               [row] { stateSlot = row.slot; clearStateBrowserImages(); saveState(); closeMenu(); }, [] { mode = "stateslots"; });
}
static void stateSlotsInput(bool up, bool down, u64 pressed) {
  const int count = (int)stateBrowserRows.size();
  if (stateSlotPick < 0) {
    if (down && count) stateSlotPick = 0;
  } else if (count) {
    if (up && stateSlotPick < 2) stateSlotPick = -1;
    if ((pressed & B_LEFT) && stateSlotPick >= 0 && stateSlotPick % 2) --stateSlotPick;
    if ((pressed & B_RIGHT) && stateSlotPick % 2 == 0 && stateSlotPick + 1 < count) ++stateSlotPick;
    if (up && stateSlotPick >= 2) stateSlotPick -= 2;
    if (down && stateSlotPick + 2 < count) stateSlotPick += 2;
  }
  if (pressed & B_A) activateStateSlot();
  else if (pressed & B_B) stateBrowserBack();
}
static void drawStateSlots() {
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, Color{0, 0, 0, 0.55f});
  const float w = 850, h = 650, x = roundf((gfx::UI_W - w) / 2), y = roundf((gfx::UI_H - h) / 2);
  gfx::rect(x, y, w, h, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });
  addHit(x, y, w, h, [] {});
  panelHeader(x + 24, y + 18, stateBrowserSaving ? "Save state" : "Load state", "");
  drawTabBack(x + 24, w - 48, y + 10, stateSlotPick < 0, [] { touchPress |= B_B; });
  const float gap = 16, cellW = (w - 48 - gap) / 2, cellH = 264, left = x + 24, top = y + 66;
  if (stateBrowserRows.empty()) textMid("No save states yet", left, top, 60, 20, col(C_DIM));
  for (int i = 0; i < (int)stateBrowserRows.size(); ++i) {
    const float cx = left + (i % 2) * (cellW + gap), cy = top + (i / 2) * (cellH + gap);
    const bool active = i == stateSlotPick || touchHolding(cx, cy, cellW, cellH);
    gfx::rect(cx, cy, cellW, cellH, col(active ? C_SEL : C_BG), 8, active ? 2 : 1, col(active ? C_ACCENT : C_LINE));
    const float px = cx + 10, py = cy + 10, pw = cellW - 20, ph = 210;
    gfx::rect(px, py, pw, ph, col(C_PANEL), 5, 1, col(C_LINE));
    if (stateBrowserImages[i]) gfx::imageDraw(stateBrowserImages[i], px + 2, py + 2, pw - 4, ph - 4);
    else {
      const string label = stateBrowserRows[i].isNew ? "+" : "No preview";
      const float size = stateBrowserRows[i].isNew ? 46 : 18;
      textMid(label, px + (pw - gfx::textWidth(label, size)) / 2, py, ph, size, col(C_DIM));
    }
    textMid(gfx::ellipsize(stateBrowserRows[i].label, cellW - 24, 19), cx + 12, cy + 220, 38, 19, col(C_TEXT));
    addHit(cx, cy, cellW, cellH, [i] { stateSlotPick = i; touchPress |= B_A; });
  }
}
