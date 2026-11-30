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
static int stateRows() { return stateManage ? (int)stateSlots.size() + 2 : 3; }
static void stateActivate(int row) {
  if (!stateManage) {
    if (row == 0) continueFrom(stateSlots[statePick].n);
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
  const float rowH = touchControls ? 64 : 44, padX = 20, padY = 18, winW = 860;
  const int rows = stateRows();
  const float listH = rows * rowH + 12, panelH = std::max(listH, 164.0f), winH = padY * 2 + 34 + 12 + panelH;
  const float x = roundf((gfx::UI_W - winW) / 2), y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: back
  addHit(x, y, winW, winH, [] {});
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, gfx::ellipsize(displayName(stateRom.name), winW - 2 * padX - 260, 22), stateManage ? "{A}: delete   {B}: back" : "{A}: choose   {B}: back");
  cy += 34 + 12;
  const float listW = winW - 2 * padX - 270;
  gfx::rect(cx, cy, listW, listH, col(C_BG), 10, 1, col(C_LINE));
  const float px = cx + listW + 16, py = cy, pw = 254, ph = 143;
  gfx::rect(px, py, pw, ph, col(C_BG), 6, 1, col(C_LINE));
  int previewSlot = !stateManage ? stateSlots[statePick].n : stateRow < (int)stateSlots.size() ? stateSlots[stateRow].n : 0;
  if (previewSlot) showStatePreview(stateFile(stateBaseFor(stateRom), previewSlot) + ".png");
  else clearStatePreview();
  if (statePreview) gfx::imageDraw(statePreview, px + 2, py + 2, pw - 4, ph - 4);
  else { const string label = "No preview"; textMid(label, px + (pw - gfx::textWidth(label, 18)) / 2, py, ph, 18, col(C_DIM)); }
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
        value = stateName(stateSlots[statePick]);
        if (stateSlots.size() > 1) {  // another state: Left / Right, or the arrows
          value = "<  " + value + "  >";
          const float vw = glyphTextWidth(value, ts - 2);
          addHit(rx + rw - 16 - vw - 6, ry, 40, rowH, [] { statePick = (statePick + (int)stateSlots.size() - 1) % (int)stateSlots.size(); stateRow = 0; });
          addHit(rx + rw - 16 - 34, ry, 40, rowH, [] { statePick = (statePick + 1) % (int)stateSlots.size(); stateRow = 0; });
        }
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
  if (!stateManage && stateRow == 0 && stateSlots.size() > 1) {
    if (pressed & B_LEFT) statePick = (statePick + (int)stateSlots.size() - 1) % (int)stateSlots.size();
    if (pressed & B_RIGHT) statePick = (statePick + 1) % (int)stateSlots.size();
  }
  if (pressed & B_A) stateActivate(stateRow);
  else if (pressed & B_B) { if (stateManage) { stateManage = false; stateRow = 2; stateArmed = -1; } else { clearStatePreview(); mode = "browser"; } }
}
