// SW2 front ends (shared, included into each app's main.cpp): opening a game that has save states.
// Play on such a game asks first: continue from a save state (the newest, or another with Left / Right), start
// without one, or manage them (delete one, or all). With Auto-load Quick-resume save on, a game with a Quick-resume
// save starts at once from it (the app's startGame loads it); without one, it asks as usual.
// Quick-resume save (resumeOnQuit): the app saves a state of its own (RESUME_SLOT) when a game is quit;
// opening the game then offers Resume first. It is not one of the player's slots.
// The app gives: stateBaseFor(rom) (its state files' path without ".state"), startGame(), loadState(), stateSlot,
// SLOT_COUNT, autoLoadState, resumeOnQuit, RESUME_SLOT, running; and fade.inc (included before this).
struct StateSlot { int n = 0; double t = 0; };  // a slot with a state, and when it was saved (ms)
static Rom stateRom;                  // the game being asked about
static vector<StateSlot> stateSlots;  // its states, newest first
static int stateRow = 0, statePick = 0;  // the highlighted row; which state Continue loads (in stateSlots)
static bool stateResume = false;      // the game has a Quick-resume save (and the Quick-resume save setting is on)
static double stateResumeTime = 0;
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
// Play: asks first when the game has save states (unless its Quick-resume save loads by itself).
static string resumeFile(const Rom& rom) { return stateFile(stateBaseFor(rom), RESUME_SLOT); }
static void playGame(const Rom& rom) {
  clearStatePreview();
  struct stat rs;
  const bool resume = resumeOnQuit && stat(resumeFile(rom).c_str(), &rs) == 0;
  if (resume && autoLoadState) { fadeStart([rom] { startGame(rom); }); return; }  // (Auto-load Quick-resume save: startGame loads it)
  vector<StateSlot> slots = readStateSlots(rom);
  if (slots.empty() && !resume) { fadeStart([rom] { startGame(rom); }); return; }
  stateRom = rom; stateSlots = slots; stateRow = 0; statePick = 0;
  stateResume = resume; stateResumeTime = resume ? (double)rs.st_mtime * 1000 : 0;
  mode = "continue";
}
static void continueFrom(int slot) {  // (behind the fade to black: the question stays in view meanwhile)
  const Rom rom = stateRom;
  fadeStart([rom, slot] {
    clearStatePreview();
    mode = "browser";
    startGame(rom);
    whenStarted([slot] { if (running && slot) { stateSlot = slot; loadState(false, slot); } });
  });
}
// The rows: Resume (when there is a Resume state), Continue from save state, Start without a save state, Manage
// save states (the last two only with states in slots); managing: Delete all and Back on top, then the Resume
// state (padlocked: it says why it cannot be deleted) and each state.
static void openContinueStateSlots();
enum { ROW_RESUME, ROW_CONTINUE, ROW_FRESH, ROW_MANAGE };
static vector<int> stateMainRows() {
  vector<int> r;
  if (stateResume) r.push_back(ROW_RESUME);
  if (!stateSlots.empty()) r.push_back(ROW_CONTINUE);
  r.push_back(ROW_FRESH);
  if (!stateSlots.empty()) r.push_back(ROW_MANAGE);
  return r;
}
static int stateRows() { return (int)stateMainRows().size(); }
static void openManageStateSlots();
static void stateActivate(int row) {
  const vector<int> rows = stateMainRows();
  const int kind = row >= 0 && row < (int)rows.size() ? rows[row] : ROW_FRESH;
  if (kind == ROW_RESUME) continueFrom(RESUME_SLOT);
  else if (kind == ROW_CONTINUE) openContinueStateSlots();
  else if (kind == ROW_FRESH) continueFrom(0);
  else openManageStateSlots();
}
static void drawContinue() {
  gfx::rect(0, 0, gfx::UI_W, gfx::UI_H, Color{0, 0, 0, 0.55f});
  const bool panel = stateResume;  // the Resume state's preview beside the list
  const float rowH = touchControls ? 64 : 44, padX = 20, padY = 18, winW = panel ? 860 : 620;
  const int rows = stateRows();
  const float listH = rows * rowH + 12, panelH = panel ? std::max(listH, 164.0f) : listH, winH = padY * 2 + 34 + 12 + panelH;
  const float x = roundf((gfx::UI_W - winW) / 2), y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: back
  addHit(x, y, winW, winH, [] {});
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, gfx::ellipsize(displayName(stateRom.name), winW - 2 * padX - 260, 22), "{A}: choose   {B}: back");
  cy += 34 + 12;
  const float listW = winW - 2 * padX - (panel ? 270 : 0);
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  if (panel) {
    const float px = cx + listW + 16, py = cy, pw = 254, ph = 143;
    gfx::rect(px, py, pw, ph, col(C_BG), 6, 1, col(C_LINE));
    const int previewSlot = RESUME_SLOT;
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
    addHit(rx, ry, rw, rowH, [i] { if (stateRow == i) stateActivate(i); else stateRow = i; });
    string label, value; Color c = col(C_TEXT);
    const int kind = stateMainRows()[i];
    if (i == 0) c = col(C_ACCENT);
    if (kind == ROW_RESUME) { label = "Continue from Quick-resume save"; value = stateWhen(stateResumeTime); }
    else if (kind == ROW_CONTINUE) label = "Continue from save state";
    else if (kind == ROW_FRESH) label = "Start without a save state";
    else { label = "Manage save states"; value = std::to_string(stateSlots.size()) + (stateSlots.size() == 1 ? " state" : " states"); }
    const float valueWidth = value.empty() ? 0 : glyphTextWidth(value, ts - 2) + 16;
    textMid(gfx::ellipsize(label, std::max(0.0f, rw - 32 - valueWidth), ts), rx + 16, ry, rowH, ts, c, i == 0 ? gfx::BOLD : gfx::REGULAR);
    if (!value.empty()) {
      const float vw = glyphTextWidth(value, ts - 2);
      glyphText(value, rx + rw - 16 - vw, ry + (rowH - (ts - 2) * 1.25f) / 2, ts - 2, col(C_DIM));
    }
  }
}
// Input on the save-state question (the app calls it for mode "continue").
static void continueInput(bool up, bool down, u64 pressed) {
  const int rows = stateRows();
  if (up) stateRow = (stateRow - 1 + rows) % rows;
  if (down) stateRow = (stateRow + 1) % rows;
  if (pressed & B_A) stateActivate(stateRow);
  else if (pressed & B_B) { clearStatePreview(); mode = "browser"; }
}

// In-game save and load browsers. A new save uses the first available slot.
struct StateBrowserRow { int slot; bool isNew; string label; bool locked = false; };  // locked: the Resume state
static int stateSlotPick = 0;
static bool stateBrowserSaving = false, stateBrowserFromContinue = false;
static bool stateBrowserManaging = false;  // Manage save states (from the question on opening a game): A deletes;
// the top row has Delete all (stateSlotPick -2) beside Back (-1)
static vector<StateBrowserRow> stateBrowserRows;
static vector<gfx::Image*> stateBrowserImages;
static void clearStateBrowserImages() {
  for (gfx::Image* img : stateBrowserImages) gfx::imageDestroy(img);
  stateBrowserImages.clear();
}
static string stateBrowserPath(int n) {
  return stateBrowserFromContinue ? stateFile(stateBaseFor(stateRom), n) : statePath(n);
}
static void openStateBrowser(bool saving, bool fromContinue, bool managing = false) {
  stateBrowserFromContinue = fromContinue; stateBrowserSaving = saving; stateBrowserManaging = managing; stateBrowserRows.clear(); clearStateBrowserImages();
  int empty = 0;
  // Managing: the Resume state first, with a padlock (made on quitting; it can't be deleted)
  if (managing && fromContinue && stateResume) stateBrowserRows.push_back({RESUME_SLOT, false, "Quick-resume save  ·  " + stateWhen(stateResumeTime), true});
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
      if (stateBrowserRows[i].isNew || stateBrowserRows[i].locked) continue;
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
static void openManageStateSlots() { openStateBrowser(false, true, true); }
static void stateBrowserBack() {
  clearStateBrowserImages();
  if (stateBrowserManaging && stateBrowserFromContinue) stateRow = std::max(0, stateRows() - 1);  // back on Manage save states
  mode = stateBrowserFromContinue ? "continue" : "menu";
}
// After a delete: the grid again, or the question when no state is left (or the game list when nothing is).
static void afterStateDelete(int pick) {
  stateSlots = readStateSlots(stateRom); statePick = 0;
  if (stateSlots.empty()) {
    clearStateBrowserImages();
    if (stateResume) { stateRow = 0; mode = "continue"; } else { clearStatePreview(); mode = "browser"; }
    return;
  }
  openManageStateSlots();
  stateSlotPick = std::min(pick, (int)stateBrowserRows.size() - 1);
}
static int deletableStates() { int n = 0; for (const auto& r : stateBrowserRows) if (!r.locked && !r.isNew) n++; return n; }
static void confirmDeleteAllStates() {
  const int n = deletableStates();
  showQuestion((n == 1 ? string("Delete your save state for this game?") : "Delete all " + std::to_string(n) + " of your save states for this game?") +
               " This can't be undone." + (stateResume ? "\n\nYour Quick-resume save is kept." : ""),
               "Delete all", "Cancel", [] { deleteStates(stateRom, 0); showToast("All save states deleted"); afterStateDelete(0); }, [] { mode = "stateslots"; });
}
static void activateStateSlot() {
  if (stateSlotPick == -2) { if (stateBrowserManaging && deletableStates()) confirmDeleteAllStates(); return; }
  if (stateSlotPick < 0) { stateBrowserBack(); return; }
  if (stateBrowserRows.empty()) return;
  const StateBrowserRow row = stateBrowserRows[stateSlotPick];
  if (stateBrowserManaging && row.locked) {
    showMessage("Your Quick-resume save is made for you each time you quit this game, so you can carry on from that "
                "moment next time. It can't be deleted.\n\nEach time you quit, it's replaced with a new one. To turn it "
                "off, go to Settings > Emulation > Quick-resume save.", [] { mode = "stateslots"; });
    return;
  }
  if (stateBrowserManaging) {
    const int pick = stateSlotPick;
    showQuestion("Delete the save state in slot " + std::to_string(row.slot) + "? This can't be undone.", "Delete", "Cancel",
                 [row, pick] { deleteStates(stateRom, row.slot); showToast("Slot " + std::to_string(row.slot) + " deleted"); afterStateDelete(pick); },
                 [] { mode = "stateslots"; });
    return;
  }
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
    else if (stateBrowserManaging && (pressed & B_LEFT) && stateSlotPick == -1) stateSlotPick = -2;  // Back -> Delete all
    else if ((pressed & B_RIGHT) && stateSlotPick == -2) stateSlotPick = -1;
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
  panelHeader(x + 24, y + 18, stateBrowserManaging ? "Manage save states" : stateBrowserSaving ? "Save state" : "Load state", "");
  drawTabBack(x + 24, w - 48, y + 10, stateSlotPick == -1, [] { touchPress |= B_B; });
  if (stateBrowserManaging && deletableStates()) {  // Delete all, left of Back
    const string label = "Delete all";
    const float bw = tabWidth(label), bx = x + 24 + (w - 48) - BACK_W - BACK_GAP - bw, by = y + 10;
    const bool held = touchHolding(bx, by - 6, bw, tabH() + 12), lit = stateSlotPick == -2 || held;
    gfx::rect(bx, by, bw, tabH(), held ? col(C_ACCENT, 0.35f) : lit ? col(C_SEL) : Color{0, 0, 0, 0}, BTN_RADIUS, 1, col(lit ? C_ACCENT : C_LINE));
    buttonTextMid(label, bx + (bw - gfx::textWidth(label, TAB_TEXT)) / 2, by, tabH(), TAB_TEXT, col(lit ? C_TEXT : C_DIM));
    addHit(bx, by - 6, bw, tabH() + 12, [] { stateSlotPick = -2; confirmDeleteAllStates(); });
  }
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
    float lx = cx + 12;
    if (stateBrowserRows[i].locked) {  // a padlock: shackle (an outlined arch) over a filled body
      const float mid = roundf(cy + 220 + 19);  // the label row's centre
      gfx::rect(lx + 3, mid - 13, 12, 14, Color{0, 0, 0, 0}, 6, 2.5f, col(C_DIM));
      gfx::rect(lx, mid - 3, 18, 13, col(C_DIM), 3);
      lx += 18 + 10;
    }
    textMid(gfx::ellipsize(stateBrowserRows[i].label, cx + cellW - 12 - lx, 19), lx, cy + 220, 38, 19, col(C_TEXT));
    addHit(cx, cy, cellW, cellH, [i] { stateSlotPick = i; touchPress |= B_A; });
  }
}
