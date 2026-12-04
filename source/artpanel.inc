// SW2 front ends (shared, included into each app's main.cpp): the details panel (the turning 3D box, the title, the description).
static void drawArtPanel(float x, float y, float w, float h, const Rom* rom) {
  gfx::rect(x, y, w, h, col(C_BG), 10, 1, col(C_LINE));
  if (!rom) return;
  // while a game's images are decoded (a few frames), the last game shown stays (no blank panel while scrolling)
  static Rom shownRom; static bool haveShown = false;
  ArtTex* ap = &artFor(rom->name);
  if (ap->loading) {
    auto it = haveShown ? artCache.find(shownRom.name) : artCache.end();
    if (it != artCache.end() && !it->second.loading) { rom = &shownRom; ap = &it->second; }
  } else { shownRom = *rom; haveShown = true; }
  if (artPanelGame != rom->name) { artPanelGame = rom->name; bioScroll = 0; artYaw = artPitch = 0; artSince = nowMs(); }  // a new game: from the top, unturned
  ArtTex& a = *ap;
  // the box: high in the panel; drag on it to turn it any way
  const float boxH = std::min(h * 0.54f, w * 1.0f), pad = 16;
  float boxCY = y + boxH * 0.5f, boxBottom = y + 60;  // (set from the box's own size below)
  // where the title and details go: under the box, or beside a tall box (its description then full width below both)
  float detX = x + pad, detW = w - 2 * pad, detTop = -1, boxCX = x + w / 2, boxHitW = w;
  if (a.img) {
    // one box shape for every game (its art stretched the little it differs), so nothing moves between games:
    // a landscape box for art wider than tall (the SNES's own boxes), a portrait one otherwise
    const float artAspect = (float)gfx::imageWidth(a.img) / gfx::imageHeight(a.img);
    const float aspect = artAspect >= 1 ? 1.37f : 0.72f;
    float fw = w * 0.7f, fh = fw / aspect;
    if (fh > boxH * 0.82f) { fh = boxH * 0.82f; fw = fh * aspect; }
    // close to the panel's top (the slight tilt and perspective need a little room above and below)
    boxCY = y + 10 + fh * 0.56f + fh * 0.10f;  // (shifted down by a tenth of the box)
    boxBottom = boxCY + fh * 0.56f;
    if (aspect < 1) {  // a tall box (NES, PS2): in the top left, the details beside it
      fw = w * 0.42f; fh = fw / aspect;
      if (fh > h * 0.5f) { fh = h * 0.5f; fw = fh * aspect; }
      boxCX = x + pad + fw * 0.62f;  // (room for its swing)
      boxCY = y + 12 + fh * 0.56f;
      boxBottom = boxCY + fh * 0.56f;
      boxHitW = fw * 1.25f + pad;
      detX = x + pad + fw * 1.25f + 10; detW = x + w - pad - detX; detTop = y + 18;
    }
    float swing;
#ifdef SW2_SNES_BOX_ROTATE
    {  // Turn continuously, pausing while dragged; keep the user's chosen angle on release.
      // The right stick turns it instead: its left-right position is the angle, from half a turn one
      // way at the far left to half a turn the other way at the far right (the front when centred).
      // Left centred for a second, the box turns on by itself again from there. Starting to turn it
      // takes a clear push to the side (past half way, and mostly sideways), so scrolling the
      // description up and down with the same stick does not turn it; once turning, it follows.
      static double last = 0, stickAt = -1e9; static float angle = 0; static string game;
      const double now = nowMs(), dt = last ? std::min(0.1, (now - last) / 1000.0) : 0; last = now;
      if (game != rom->name) { game = rom->name; angle = 0; }
      const float dead = 0.15f, sx = artStickX, sy = artStickY;
      const bool turning = now - stickAt < 1000;
      if (turning ? fabsf(sx) > dead : fabsf(sx) > 0.5f && fabsf(sx) > 2 * fabsf(sy)) stickAt = now;
      if (now - stickAt < 1000) {
        const float s = fabsf(sx) > dead ? (sx > 0 ? 1 : -1) * std::min(1.0f, (fabsf(sx) - dead) / (1 - dead)) : 0;
        const float d = fmodf(s * 180 - angle + 540, 360) - 180;  // to the stick's angle, the shortest way
        angle = fmodf(angle + d * (1 - (float)exp(-dt * 14)) + 360, 360);
        artPitch *= (float)exp(-dt * 8);
      } else if (!(touchIsDown && now - artTouchedAt < 150)) {
        angle = fmodf(angle + (float)dt * 24.0f, 360.0f);
        artPitch *= (float)exp(-dt * 8);
      }
      swing = angle;
    }
#else
    {  // let go: ease back to the normal swing (the shortest way round)
      static double last = 0; const double now = nowMs(), dt = last ? std::min(0.1, (now - last) / 1000.0) : 0; last = now;
      if (!(touchIsDown && now - artTouchedAt < 150)) {
        artYaw = fmodf(artYaw, 360); if (artYaw > 180) artYaw -= 360; if (artYaw < -180) artYaw += 360;
        artPitch = fmodf(artPitch, 360); if (artPitch > 180) artPitch -= 360; if (artPitch < -180) artPitch += 360;
        const float k = (float)exp(-dt * 8);  // about half a second
        artYaw *= k; artPitch *= k;
        if (fabsf(artYaw) < 0.05f) artYaw = 0;
        if (fabsf(artPitch) < 0.05f) artPitch = 0;
      }
    }
    {  // an even, slow swing left and right, from facing straight ahead when the game is highlighted;
       // the right stick turns it instead, as on the turning box above (a clear sideways push starts
       // it; half a turn either way at the far left and right); a second after it is left centred,
       // the swing starts again from the front
      static double last = 0, stickAt = -1e9; static float steerAngle = 0; static bool steering = false;
      const double now = nowMs(), dt = last ? std::min(0.1, (now - last) / 1000.0) : 0; last = now;
      const float dead = 0.15f, sx = artStickX, sy = artStickY;
      const bool turning = now - stickAt < 1000;
      if (turning ? fabsf(sx) > dead : fabsf(sx) > 0.5f && fabsf(sx) > 2 * fabsf(sy)) stickAt = now;
      if (now - stickAt < 1000) {
        if (!steering) { steering = true; steerAngle = 32 * sinf((float)((now - artSince) / 1000.0) * 0.55f); }
        const float st = fabsf(sx) > dead ? (sx > 0 ? 1 : -1) * std::min(1.0f, (fabsf(sx) - dead) / (1 - dead)) : 0;
        const float d = fmodf(st * 180 - steerAngle + 540, 360) - 180;  // to the stick's angle, the shortest way
        steerAngle = fmodf(steerAngle + d * (1 - (float)exp(-dt * 14)) + 540, 360) - 180;
        swing = steerAngle;
      } else {
        if (steering) { steering = false; artSince = now; }  // (centred: the swing goes on from the front)
        swing = 32 * sinf((float)((now - artSince) / 1000.0) * 0.55f);
      }
    }
#endif
    const float yaw = swing + artYaw, pitch = 6 + artPitch;
    // for now (until the ScreenScraper sides): the front's art on a black box
    gfx::clip((int)x + 2, (int)y + 2, (int)w - 4, (int)h - 4);  // never past the panel's border, however it is turned
    // the box's depth: from its side image's proportions (ScreenScraper), else a typical box's
    const float depth = a.sideRatio > 0 ? std::max(fw, fh) * std::min(0.35f, std::max(0.03f, a.sideRatio)) : fh * boxDepthRatio(boxart::region(rom->name));
    gfx::box3D(a.img, a.back, a.spineImg, boxCX, boxCY, fw, fh, depth, yaw, pitch, a.sideColor);
    gfx::noClip();
    addMoveHit(x, y, boxHitW, std::max(boxH, boxBottom - y), [](float dx, float dy) { artYaw += dx * 0.6f; artPitch -= dy * 0.6f; artTouchedAt = nowMs(); });
  } else {
    if (a.loading) return;  // (its images on their way: the details are drawn when they are in)
    const string msg = boxart::status().running ? boxArtProgress() : a.hasInfo ? "No box art found" : "";
    if (!a.hasInfo && !boxart::status().running) {  // nothing at all yet: say where to get it
      float my = y + 20;
      for (auto& l : wrap("No box art or description. Go to Settings to download missing box art and descriptions.", w - 2 * 16, 17)) { gfx::text(l, x + 16, my, 17, col(C_DIM)); my += 24; }
      return;
    }
    textMid(msg, x + (w - gfx::textWidth(msg, 16)) / 2, y + 20, 22, 16, col(C_DIM));
  }
  // the details: title, developer / year / genre, the description (it scrolls: touch, or the right stick)
  const bool beside = detTop >= 0;  // a tall box: the details beside it (then a screenshot), the description below
  const bool flow = false; const float off = 0;
  float ty = beside ? detTop : boxBottom + 10;  // the details: beside a tall box, otherwise straight under the box
  const float tw = w - 2 * pad, bottom = y + h - pad;
  const string title = a.hasInfo && !a.title.empty() ? a.title : stripNes(rom->name);
  // the year and the genre: one line ("1995  ·  RPG"), or, beside a tall box, each on its own line
  vector<string> line2s;
  if (!a.line2.empty()) {
    if (!beside) line2s.push_back(a.line2);
    else { const string sep = "  \u00b7  "; size_t p = 0, q; while ((q = a.line2.find(sep, p)) != string::npos) { line2s.push_back(a.line2.substr(p, q - p)); p = q + sep.size(); } line2s.push_back(a.line2.substr(p)); }
  }
  if (beside) {  // beside a tall box: the box's back at the top, the details underneath ending level with the box's bottom
    const float boxTop = boxCY - (boxBottom - boxCY);
    const float faceTop = boxTop + (boxBottom - boxTop) * 0.05f, faceBottom = boxBottom - (boxBottom - boxTop) * 0.05f;  // its front face (not the tilt)
    float detH = wrap(title, detW, 22, gfx::BOLD).size() * 28.0f;
    if (!a.line.empty()) detH += wrap(a.line, detW, 17).size() * 24.0f;
    for (const string& l2 : line2s) detH += wrap(l2, detW, 17).size() * 24.0f;
    // the back and the details under it, as one block centred on the box
    float bw = 0, bh = 0;
    if (a.back) {  // the column's full width, smaller only if the block would be taller than the box
      const float ba = (float)gfx::imageWidth(a.back) / gfx::imageHeight(a.back);
      const float room = faceBottom - faceTop - detH - 10;
      bw = detW; bh = bw / ba;
      if (bh > room) { bh = std::max(0.0f, room); bw = bh * ba; }
      if (bh <= 30) bw = bh = 0;
    }
    const float blockH = (bh > 0 ? bh + 10 : 0) + detH;
    float top = std::max(y + 12, boxCY - blockH / 2);
    if (bh > 0) { gfx::imageDraw(a.back, detX, top, bw, bh); top += bh + 10; }
    ty = top;
  }
  for (auto& l : wrap(title, detW, 22, gfx::BOLD)) { if (ty + 28 > bottom) break; gfx::text(l, detX, ty, 22, col(C_TEXT), gfx::BOLD); ty += 28; }
  if (!a.line.empty()) for (auto& l : wrap(a.line, detW, 17)) { if (ty + 24 > bottom) break; gfx::text(l, detX, ty + 2, 17, col(C_TEXT)); ty += 24; }
  for (const string& l2 : line2s) for (auto& l : wrap(l2, detW, 17)) { if (ty + 24 > bottom) break; gfx::text(l, detX, ty + 2, 17, col(C_TEXT)); ty += 24; }
  if (beside) {  // under the details, beside the box: a gameplay screenshot, as large as fits; then the description below both
    ty = std::max(ty, boxBottom + 4);
  }
  bioScrollMax = 0;
  if (!a.hasInfo) {
    for (auto& l : wrap("No description. Go to Settings to download missing box art and descriptions.", tw, 17)) { if (ty + 24 > bottom) break; gfx::text(l, x + pad, ty + 4, 17, col(C_DIM)); ty += 24; }
    return;
  }
  if (a.bio.empty()) { if (ty + 24 <= bottom) gfx::text("No description found", x + pad, ty + 4, 17, col(C_DIM)); return; }
  const float BIO = 18, LINE = 26;
  // the description's lines: beside a tall box (its column) while level with it, then full width
  struct BioLine { string text; bool last; float lx, lw, cy; };  // cy: where it sits, unscrolled
  vector<BioLine> lines;
  const float startY = ty + off + 6;  // (unscrolled)
  float cyAt = startY;
  auto widthAt = [&](float cy, float& lx) { if (flow && cy < boxBottom + 4) { lx = detX; return detW; } lx = x + pad; return tw - 10; };
  {
    size_t p = 0;
    while (p <= a.bio.size()) {
      size_t e = a.bio.find('\n', p); if (e == string::npos) e = a.bio.size();
      const string para = a.bio.substr(p, e - p);
      vector<string> ws; { size_t q = 0; while (q < para.size()) { size_t sp = para.find(' ', q); if (sp == string::npos) sp = para.size(); if (sp > q) ws.push_back(para.substr(q, sp - q)); q = sp + 1; } }
      size_t k = 0;
      if (ws.empty()) { cyAt += LINE; }
      while (k < ws.size()) {
        float lx; const float lw = widthAt(cyAt, lx);
        string line = ws[k++];
        while (k < ws.size() && gfx::textWidth(line + " " + ws[k], BIO) <= lw) line += " " + ws[k++];
        lines.push_back(BioLine{line, k >= ws.size(), lx, lw, cyAt});
        cyAt += LINE;
      }
      p = e + 1;
    }
  }
  const float areaTop = flow ? y + 4 : ty + 6, areaBottom = y + h - pad;
  const float areaH = areaBottom - areaTop;
  if (areaH < LINE) return;
  // scrolling: the description's end reaching the panel's bottom
  bioScrollMax = flow ? std::max(0.0f, cyAt - areaBottom) : std::max(0.0f, cyAt - startY - areaH);
  bioScroll = std::max(0.0f, std::min(bioScrollMax, bioScroll));
  const float shift = flow ? bioScroll : (startY - areaTop) + bioScroll;  // content y -> screen y
  gfx::clip((int)x, (int)areaTop, (int)w, (int)areaH);
  for (const BioLine& L : lines) {
    const float ly = L.cy - shift;
    if (ly + LINE < areaTop || ly > areaBottom) continue;
    vector<string> ws; { size_t q = 0; while (q < L.text.size()) { size_t sp = L.text.find(' ', q); if (sp == string::npos) sp = L.text.size(); if (sp > q) ws.push_back(L.text.substr(q, sp - q)); q = sp + 1; } }
    float wordsW = 0; for (auto& wd : ws) wordsW += gfx::textWidth(wd, BIO);
    const float gap = ws.size() > 1 ? (L.lw - wordsW) / (ws.size() - 1) : 0;
    if (L.last || ws.size() < 2 || gap > BIO * 1.6f) { gfx::text(L.text, L.lx, ly, BIO, col(C_TEXT)); continue; }  // a paragraph's end, or too stretched: as it is
    float wx = L.lx;
    for (auto& wd : ws) { gfx::text(wd, wx, ly, BIO, col(C_TEXT)); wx += gfx::textWidth(wd, BIO) + gap; }
  }
  gfx::noClip();
  if (bioScrollMax > 0) {  // how far through: a thin bar
    const float contentH = bioScrollMax + areaH, bh = std::max(24.0f, areaH * areaH / contentH), by = areaTop + (areaH - bh) * (bioScroll / bioScrollMax);
    gfx::rect(x + w - 8, areaTop, 3, areaH, col(C_LINE), 1.5f);
    gfx::rect(x + w - 8, by, 3, bh, col(C_DIM), 1.5f);
  }
  if (!flow) addMoveHit(x, areaTop, w, areaH, [](float, float dy) { bioScroll -= dy; });  // touch: drag the text
}
