// SW2 front ends (shared, included into each app's main.cpp): the game list's order (tabs, sorts, search).
/* ---------------- ROM list ---------------- */
static bool naturalLess(const string& a0, const string& b0) {
  string a = lower(a0), b = lower(b0);
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
      size_t i2 = i, j2 = j;
      while (i2 < a.size() && isdigit((unsigned char)a[i2])) i2++;
      while (j2 < b.size() && isdigit((unsigned char)b[j2])) j2++;
      double x = atof(a.substr(i, i2 - i).c_str()), y = atof(b.substr(j, j2 - j).c_str());
      if (x != y) return x < y;
      i = i2; j = j2; continue;
    }
    if (a[i] != b[j]) return a[i] < b[j];
    i++; j++;
  }
  return a.size() - i < b.size() - j;
}
static string displayName(const string& name);  // the title or the file name, as the list shows it
static u64 romAddedTimeCached(const string& path);
static void orderRoms() {
  const int romSort = romSortByView[listView];
  string cur = selected < (int)roms.size() ? roms[selected].name : "";
  vector<Rom> list;
  if (listView == 1) {
    for (auto& r : allRoms) if (contains(favourites, r.name)) list.push_back(r);
    std::sort(list.begin(), list.end(), [](const Rom& a, const Rom& b) { return naturalLess(a.name, b.name); });
  } else if (listView == 2) {
    for (auto& n : recentGames) for (auto& r : allRoms) if (r.name == n) { list.push_back(r); break; }
  } else {
    list = allRoms;
    auto rank = [](const Rom& r) -> std::pair<int, int> {
      if (contains(favourites, r.name)) return {0, 0};
      int k = indexOf(recentGames, r.name);
      return k >= 0 ? std::make_pair(1, k) : std::make_pair(2, 0);
    };
    std::stable_sort(list.begin(), list.end(), [&](const Rom& a, const Rom& b) {
      auto x = rank(a), y = rank(b);
      if (x != y) return x < y;
      return naturalLess(a.name, b.name);
    });
  }
  if (romSort != DefaultOrder) {
    std::map<string, size_t> playedRank;
    if (romSort == PlayedAsc || romSort == PlayedDesc) {
      for (size_t i = 0; i < playHistory.size(); i++) playedRank.emplace(playHistory[i], i);
    }
    const auto rank = [&](const Rom& r) {
      auto it = playedRank.find(r.name);
      return it == playedRank.end() ? playHistory.size() : it->second;
    };
    if (romSort == AddedAsc || romSort == AddedDesc) for (Rom& r : list) r.added = romAddedTimeCached(r.dir + "/" + r.name);  // (read only for this sort)
    std::stable_sort(list.begin(), list.end(), [&](const Rom& a, const Rom& b) {
      if (romSort == PlayedAsc || romSort == PlayedDesc) {
        const size_t x = rank(a), y = rank(b);
        if ((x == playHistory.size()) != (y == playHistory.size())) return x < y;
        if (x != y) return romSort == PlayedDesc ? x < y : x > y;
      } else if (romSort == AddedAsc || romSort == AddedDesc) {
        if ((a.added == 0) != (b.added == 0)) return a.added != 0;
        if (a.added != b.added) return romSort == AddedAsc ? a.added < b.added : a.added > b.added;
      }
      const string an = displayName(a.name), bn = displayName(b.name);
      return romSort == NameDesc ? naturalLess(bn, an) : naturalLess(an, bn);
    });
  }
  if (!searchQuery.empty()) {
    const string q = lower(searchQuery);
    vector<Rom> kept;
    for (auto& r : list) if (lower(displayName(r.name)).find(q) != string::npos || lower(stripNes(r.name)).find(q) != string::npos) kept.push_back(r);  // the title or the file name
    list = kept;
  }
  roms = list; selected = 0; top = 0;
  if (!cur.empty()) for (size_t i = 0; i < roms.size(); i++) if (roms[i].name == cur) selected = (int)i;
}
// Time played per game (seconds, by file name) in playtime.json: counted while
// a game runs (also behind an unpaused menu), saved every 5 minutes, when a
// game is quit and when the app exits.
static Json playtime = Json::object();
static double playAccumSec = 0, playSavedAt = 0;
