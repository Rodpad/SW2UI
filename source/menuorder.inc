// Put the most frequently used items first; retain source order for anything not listed.
template<class Item> static void orderMenuItems(vector<Item>& items, const vector<string>& priority) {
  auto rank = [&](const string& label) { auto i = std::find(priority.begin(), priority.end(), label); return (size_t)(i - priority.begin()); };
  std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) { return rank(a.label) < rank(b.label); });
}
static const vector<string>& menuPriority(int cat, bool settings) {
  static const vector<string> game = {"Resume", "Load state", "Save state", "Quit game", "Reset game settings", "Cheats...", "Save screenshot", "Reset", "Advanced options"};
  static const vector<string> emu = {"Core", "Quick-resume save", "Auto-load Quick-resume save", "Resolution", "PS2 CPU speed", "Emulated CPU speed (next start)", "PS2 CPU cycle skip", "Emulated CPU cycle skip (next start)", "Run-ahead", "Rewind speed", "Fast-forward speed", "Turbo speed", "Stats", "GPU readbacks", "Blending accuracy", "Switch 2 CPU clock", "Switch 2 CPU clock (next start)"};
  static const vector<string> pic = {"Settings for", "Shader", "Aspect", "Scale", "Overscan", "Palette", "Signal", "Brightness boost", "Curvature", "Corner radius", "Corner softness", "Vignette", "Vignette size", "Display", "Frame delay (60 Hz)"};
  static const vector<string> controls = {"Volume", "Player 1 buttons", "Player 2 buttons", "Pair controllers", "Multitap (players 3-4)", "Player 3 buttons", "Player 4 buttons", "Rewind", "Fast-forward", "Controller profile", "Apply controller profile", "Save controller profile", "Delete controller profile", "Reset button mapping", "Reset buttons to standard", "Vibration", "Audio filter", "Audio buffer"};
  static const vector<string> app = {"Theme", "Game list view", "Game details panel", "Game names", "UI size", "Stats", "Download missing box art and descriptions", "Download all box art and descriptions", "Memory cards", "ROM folder", "BIOS folder", "On-screen Menu button", "Pause in menu", "In-game menu background", "Advanced options", "Debug logging", "Reset all settings", "Licences & credits", "Check for updates at start", "Updates", "Check for updates", "Version"};
  if (settings) return cat == 0 ? emu : cat == 1 ? pic : cat == 2 ? controls : app;
  return cat == 0 ? game : cat == 1 ? emu : cat == 2 ? pic : controls;
}
