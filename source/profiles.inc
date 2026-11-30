// Named controller layouts, shared by the front ends. A profile holds every player's mapping;
// applying one to a game makes that game's own copy, so later profile edits do not change it.
static Json controllerProfiles = Json::object();
static bool profilesLoaded = false, profileDeleteArmed = false;
static int controllerProfile = 0;
static string profilesPath() { return string(DATA_DIR) + "/controller-profiles.json"; }
static bool writeControllerProfiles() {
  const string path = profilesPath(), temp = path + ".new";
  if (!writeText(temp, controllerProfiles.dump()) || rename(temp.c_str(), path.c_str()) != 0) {
    remove(temp.c_str());
    return false;
  }
  return true;
}
static void loadControllerProfiles() {
  if (profilesLoaded) return;
  profilesLoaded = true;
  string text; Json data;
  if (readText(profilesPath(), text) && Json::parse(text, data) && data.type == Json::OBJ) controllerProfiles = data;
}
static vector<string> controllerProfileNames() {
  loadControllerProfiles();
  vector<string> names = {"None"};
  for (const auto& kv : controllerProfiles.o) names.push_back(kv.first);
  return names;
}
static void saveControllerProfile(bool forGame) {
  loadControllerProfiles();
  SwkbdConfig kbd;
  if (R_FAILED(swkbdCreate(&kbd, 0))) { showToast("The keyboard could not open"); return; }
  swkbdConfigMakePresetDefault(&kbd);
  swkbdConfigSetHeaderText(&kbd, "Name controller profile");
  swkbdConfigSetGuideText(&kbd, "A name for these player layouts");
  swkbdConfigSetStringLenMax(&kbd, 40);
  char out[128] = "";
  const Result rc = swkbdShow(&kbd, out, sizeof out); swkbdClose(&kbd);
  if (R_FAILED(rc) || !out[0]) return;
  const string name = out;
  if (controllerProfiles.get(name)) { showToast("A profile with that name already exists"); return; }
  Json layouts = Json::array();
  const GamePadMap* game = nullptr;
  if (forGame && running) { auto it = gamePadMaps.find(running->name); if (it != gamePadMaps.end()) game = &it->second; }
  for (int pl = 0; pl < PROFILE_PLAYERS; pl++) {
    Json buttons = Json::array();
    for (int i = 0; i < PROFILE_BUTTONS; i++) buttons.a.push_back(Json::number(game ? game->m[pl][i] : padMap[pl][i]));
    layouts.a.push_back(buttons);
  }
  controllerProfiles.set(name, layouts);
  if (!writeControllerProfiles()) { controllerProfiles.remove(name); showToast("Could not save the profile"); return; }
  controllerProfile = (int)controllerProfiles.o.size(); profileDeleteArmed = false;
  showToast("Controller profile saved");
}
static void applyControllerProfile(bool forGame) {
  loadControllerProfiles();
  if (controllerProfile < 1 || controllerProfile > (int)controllerProfiles.o.size()) { showToast("Choose a controller profile first"); return; }
  const Json& layouts = controllerProfiles.o[controllerProfile - 1].second;
  if (!layouts.isArr() || layouts.a.size() != PROFILE_PLAYERS) { showToast("This profile is invalid"); return; }
  GamePadMap copy;
  for (int pl = 0; pl < PROFILE_PLAYERS; pl++) {
    const Json& buttons = layouts.a[pl];
    if (!buttons.isArr() || buttons.a.size() != PROFILE_BUTTONS) { showToast("This profile is invalid"); return; }
    for (int i = 0; i < PROFILE_BUTTONS; i++) {
      if (!buttons.a[i].isNum()) { showToast("This profile is invalid"); return; }
      const int bit = (int)buttons.a[i].n;
      if (bit != -1 && (bit < 0 || bit >= 28 || !(MAPPABLE & (1ull << bit)))) { showToast("This profile is invalid"); return; }
      copy.m[pl][i] = bit;
    }
  }
  if (forGame && running) gamePadMaps[running->name] = copy;
  else memcpy(padMap, copy.m, sizeof padMap);
  saveSettings(); profileDeleteArmed = false;
  showToast(forGame ? "Profile applied to this game" : "Profile applied to all games");
}
static void deleteControllerProfile() {
  loadControllerProfiles();
  if (controllerProfile < 1 || controllerProfile > (int)controllerProfiles.o.size()) { showToast("Choose a controller profile first"); return; }
  if (!profileDeleteArmed) { profileDeleteArmed = true; showToast("Press again to delete this profile"); return; }
  const auto saved = controllerProfiles;
  const string name = controllerProfiles.o[controllerProfile - 1].first;
  controllerProfiles.remove(name);
  if (!writeControllerProfiles()) { controllerProfiles = saved; showToast("Could not delete the profile"); return; }
  controllerProfile = 0; profileDeleteArmed = false; showToast("Controller profile deleted");
}
