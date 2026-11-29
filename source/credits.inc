// SW2 front ends (shared, included into each app's main.cpp): Settings > App > Licences & credits.
// A list of entries (this app and its credits first, then every licence in romfs:/licenses) and the chosen one's
// text beside it. Up / Down: an entry; L / R (ZL / ZR): a page of its text; B: back. Touch: tap an entry, drag
// the text.
// The app gives: APP_NAME, APP_VERSION, APP_CREDITS (its own lines), mode.
struct CreditEntry { string title, path, text; };
static vector<CreditEntry> credits;
static int creditSel = 0, creditTop = 0, creditScroll = 0;
static vector<string> creditLines; static int creditLinesFor = -1;  // the chosen entry's text, wrapped (once)
static string creditTitle(string file) {  // "ouncevk-mesa-MIT.rst" -> "ouncevk mesa MIT"
  const size_t dot = file.rfind('.');
  if (dot != string::npos) file = file.substr(0, dot);
  for (char& c : file) if (c == '-' || c == '_') c = ' ';
  return file;
}
static void openCredits() {
  credits.clear();
  CreditEntry me; me.title = string(APP_NAME) + " " + APP_VERSION;
  me.text = string(APP_NAME) + " " + APP_VERSION + "\nBy Rodpad.\n\n" + APP_CREDITS +
            "\n\nBox art and game descriptions: ScreenScraper (screenscraper.fr), downloaded on the console.\n\n"
            "The licences of the software and fonts it includes follow in this list.";
  credits.push_back(me);
  vector<string> files;
  if (DIR* d = opendir("romfs:/licenses")) {
    while (struct dirent* e = readdir(d)) if (e->d_name[0] != '.') files.push_back(e->d_name);
    closedir(d);
  }
  std::sort(files.begin(), files.end(), [](const string& a, const string& b) { return lower(a) < lower(b); });
  for (const string& f : files) credits.push_back(CreditEntry{creditTitle(f), "romfs:/licenses/" + f, ""});
  creditSel = creditTop = creditScroll = 0; creditLinesFor = -1;
  mode = "credits";
}
static void drawCredits() {
  const float winW = std::min(1240.0f, gfx::UI_W - 2 * SCREEN_MARGIN), winH = std::min(760.0f, gfx::UI_H - 2 * SCREEN_MARGIN), padX = 20, padY = 18;
  const float x = roundf((gfx::UI_W - winW) / 2), y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  addHit(0, 0, gfx::UI_W, gfx::UI_H, [] { touchPress |= B_B; });  // outside: back
  addHit(x, y, winW, winH, [] {});
  float cx = x + padX, cy = y + padY;
  panelHeader(cx, cy, "Licences & credits", "L / R: page   {B}: back");
  cy += 34 + 12;
  const float listW = 330, bodyH = winH - (cy - y) - padY, rowH = touchControls ? 56 : 34;
  const int total = (int)credits.size(), vis = std::max(3, (int)((bodyH - 12) / rowH));
  if (!touchScrolled) {
    if (creditSel < creditTop) creditTop = creditSel;
    if (creditSel >= creditTop + vis) creditTop = creditSel - vis + 1;
  }
  creditTop = std::max(0, std::min(std::max(0, total - vis), creditTop));
  gfx::rect(cx, cy, listW, bodyH, col(C_BG), 10, 1, col(C_LINE));
  for (int k = 0; k < vis && creditTop + k < total; k++) {
    const int i = creditTop + k;
    const float rx = cx + 6, ry = cy + 6 + k * rowH, rw = listW - 12 - (total > vis ? 10 : 0);
    const bool active = i == creditSel || touchHolding(rx, ry, rw, rowH);
    if (active) { gfx::rect(rx, ry, rw, rowH, col(C_SEL), 6); gfx::rect(rx, ry, 4, rowH, col(C_ACCENT), 2); }
    addHit(rx, ry, rw, rowH, [i] { if (creditSel != i) { creditSel = i; creditScroll = 0; } });
    const float ts = touchControls ? 20 : 17;
    textMid(gfx::ellipsize(credits[i].title, rw - 24, ts), rx + 14, ry, rowH, ts, col(i == 0 ? C_ACCENT : C_TEXT), i == 0 ? gfx::BOLD : gfx::REGULAR);
  }
  addHit(cx, cy, listW, bodyH, nullptr, [total, vis](int rows) { creditTop = std::max(0, std::min(std::max(0, total - vis), creditTop + rows)); touchScrolled = true; });
  if (total > vis) scrollbar(cx + listW - 12, cy + 6, bodyH - 12, total, vis, creditTop, &creditTop);
  // the chosen entry's text
  const float tx = cx + listW + 14, tw = x + winW - padX - tx, ts = 16, lineH = 22;
  gfx::rect(tx, cy, tw, bodyH, col(C_BG), 10, 1, col(C_LINE));
  if (creditSel >= total) return;
  CreditEntry& e = credits[creditSel];
  if (creditLinesFor != creditSel) {
    if (e.text.empty() && !e.path.empty()) { if (!readText(e.path, e.text)) e.text = "(could not be read)"; }
    string t; for (char c : e.text) if (c != '\r' && c != '\f') t += c == '\t' ? ' ' : c;  // (plain lines: no tabs, carriage returns or page breaks)
    creditLines = wrap(t, tw - 32 - 10, ts);
    creditLinesFor = creditSel;
  }
  const int lines = (int)creditLines.size(), page = std::max(1, (int)((bodyH - 24) / lineH));
  creditScroll = std::max(0, std::min(std::max(0, lines - page), creditScroll));
  gfx::clip((int)tx, (int)cy + 4, (int)tw, (int)bodyH - 8);
  for (int k = 0; k < page && creditScroll + k < lines; k++)
    gfx::text(creditLines[creditScroll + k], tx + 16, cy + 12 + k * lineH, ts, col(creditSel == 0 && creditScroll + k == 0 ? C_TEXT : C_DIM));
  gfx::noClip();
  addHit(tx, cy, tw, bodyH, nullptr, [lines, page](int rows) { creditScroll = std::max(0, std::min(std::max(0, lines - page), creditScroll + rows)); });
  if (lines > page) scrollbar(tx + tw - 12, cy + 6, bodyH - 12, lines, page, creditScroll, &creditScroll);
}
// Input on the credits screen (the app calls it for mode "credits").
static void creditsInput(bool up, bool down, u64 pressed) {
  const int total = (int)credits.size();
  if (total && up) { creditSel = (creditSel - 1 + total) % total; creditScroll = 0; touchScrolled = false; }
  if (total && down) { creditSel = (creditSel + 1) % total; creditScroll = 0; touchScrolled = false; }
  const int page = 20;
  if (pressed & (B_R | HidNpadButton_ZR)) creditScroll += page;
  if (pressed & (B_L | HidNpadButton_ZL)) creditScroll = std::max(0, creditScroll - page);
  if (pressed & B_B) mode = "settings";
}
