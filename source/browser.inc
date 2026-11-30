// SW2 front ends (shared, included into each app's main.cpp): the game list screen (header, list or grid, footer).
// The app gives: APP_NAME, ROM_HINT, STAR_TOP and the game list's state.
static void drawBrowser() {
  const float padX = 20, padY = 18, gap = 12, divGap = 36;  // (divGap: the divider in its middle, 18 from the R badge and from the search box)
  // the tabs with their L and R badges: [L] 10 tabs 10 [R] (drawTabBar's spacing), so the divider after them is centred
  const float tabsW = (28 + 10) + tabsWidth(LIST_VIEWS) + (8 + 2 + 28), sortW = sortWidth();
  const vector<float> fw = footerWidths(gfx::UI_W - 2 * SCREEN_MARGIN - 2 * 20 - 16);  // (the footer row: the window less its padding and the scroll bar's gutter)
  float footW = 0; for (float w : fw) footW += w + 8;
  const float titleW = roundf(10 + 12 + gfx::textWidth(APP_NAME, 26, gfx::BOLD) + 24);  // accent bar, title, space before the tabs
  const float headW = titleW + tabsW + divGap + SEARCH_MIN + gap + sortW;
  const float winW = gfx::UI_W - 2 * SCREEN_MARGIN, innerW = winW - 2 * padX;  // the whole screen, but for the margin
  (void)headW; (void)footW;  // (+16: the scroll bar's gutter)
  int VIS = std::max(1, std::min((int)roms.size(), maxRows()));
  if (!touchScrolled) {
    if (selected < top) top = selected;
    if (selected >= top + VIS) top = selected - VIS + 1;
  }
  if (top > std::max(0, (int)roms.size() - VIS)) top = std::max(0, (int)roms.size() - VIS);
  string empty;
  if (roms.empty() && !searchQuery.empty()) {
    empty = string(listView == 1 ? "No favourites" : listView == 2 ? "No recently played games" : "No games") + " match \"" + searchQuery + "\".\n\n" +
            "Clear the search with the \u00d7 in the search field, or press + to search for something else.";
  } else if (roms.empty()) {
    if (listView == 1) empty = "No favourites yet.\n\nHighlight a game in All or Recent and press - (or use the Favourite button).";
    else if (listView == 2) empty = "No recently played games yet.";
    else empty = "No games found in\n\n    " + romDir + "\n\nCopy " + string(ROM_HINT) + " there, or into folders inside it, for example over FTP, then choose Refresh. The folder can be changed in Settings.";
  }
  float listInnerW = innerW - 16;  // the scrollbar's gutter always kept: the list never changes width
  // The games on the left, the highlighted game's box art (on a 3D box) on the right.
  const float ART_W = detailsPanel ? roundf(listInnerW * 0.36f) : 0, gridW = detailsPanel ? listInnerW - ART_W - 16 : listInnerW;
  vector<string> emptyLines = empty.empty() ? vector<string>() : wrap(empty, gridW - 32, 17);
  float head = 0;  // (no line above the list: its column headings are inside it, at its top)
  const float footH = btnH() + 14;
  // the list takes all the height left (the screen, but for the margin)
  float listH = gfx::UI_H - 2 * SCREEN_MARGIN - (padY * 2 + tabRowH() + 10 + head + 12 + footH);
  float winH = padY * 2 + tabRowH() + 10 + head + listH + 12 + footH;
  float x = (gfx::UI_W - winW) / 2, y = roundf((gfx::UI_H - winH) / 2);
  gfx::rect(x, y, winW, winH, col(C_PANEL), 14, 1, col(C_LINE));
  float cx = x + padX, cy = y + padY;
  // One row: the title, tabs | search field, sort (the game count is in the list's heading, the
  // version in Settings -> App), so the list gets the room.
  gfx::rect(cx, cy + (tabH() - 26) / 2, 10, 26, col(C_ACCENT), 2);
  { const bool it = gfx::italic; gfx::italic = false; textMid(APP_NAME, cx + 22, cy, tabH(), 26, col(C_TEXT), gfx::BOLD); gfx::italic = it; }  // (the logo: upright)
  // Tabs | search field, sort
  drawTabBar(cx + titleW, cy, LIST_VIEWS, listView, focusArea == "tabs" ? (headIndex < 0 ? listView : headIndex < (int)LIST_VIEWS.size() ? headIndex : -1) : -1,
             [](int i) { if (i != listView) { listView = i; roms.clear(); orderRoms(); } focusArea = "tabs"; headIndex = -1; }, true);  // L and R (SL / SR) cycle them: their badges show it
  {
    gfx::rect(roundf(cx + titleW + tabsW + divGap / 2) - 1, cy + 8, 2, tabH() - 16, col(C_LINE), 1);  // divider
    // the search field takes the room from the divider to the sort control (right-aligned with the list's edge)
    const float searchX = cx + titleW + tabsW + divGap, searchW = cx + listInnerW - sortW - gap - searchX;
    float hx = searchX;
    const bool searching = !searchQuery.empty();
    {
      const bool focus = focusArea == "tabs" && headIndex == (int)LIST_VIEWS.size(), lit = (footFlash == 6 && nowMs() < footFlashUntil) || touchHolding(hx, cy - 4, searchW - (searching ? 44 : 0), tabH() + 8);
      gfx::rect(hx, cy, searchW, tabH(), lit ? col(C_ACCENT, 0.35f) : focus ? col(C_SEL) : col(C_BG), BTN_RADIUS, focus || lit ? 2 : 1, col(searching || focus || lit ? C_ACCENT : C_LINE));
    }
    const float clearW = searching ? 52 : 0;  // the x: a 30 circle, 14 in from the field's right edge (clear of its rounded corner)
    const string shown = searching ? searchQuery : "Search games";
    buttonTextMid(gfx::ellipsize(shown, searchW - 22 - clearW - 16, BUB), hx + 18, cy, tabH(), BUB, col(searching ? C_TEXT : C_DIM));
    addHit(hx, cy - 4, searchW - clearW, tabH() + 8, [] { pressFooter(6); });
    if (searching) {  // clear
      const float bx = hx + searchW - clearW;
      const bool cf = focusArea == "tabs" && headIndex == (int)LIST_VIEWS.size() + 1,
                 cl = (footFlash == 8 && nowMs() < footFlashUntil) || touchHolding(bx - 4, cy - 4, clearW + 8, tabH() + 8);
      const float d = 30, ox = hx + searchW - 14 - d, oy = roundf(cy + (tabH() - d) / 2);
      gfx::badge("\u00d7", ox, oy, d, d, d / 2, cl ? col(C_ACCENT) : cf ? col(C_ACCENT, 0.6f) : col(C_LINE), 21, col(C_TEXT), gfx::REGULAR, cf ? 2 : 0, col(C_TEXT));
      addHit(bx - 4, cy - 4, clearW + 8, tabH() + 8, [] { pressFooter(8); });
    }
    hx += searchW + gap;
    const string sortT = "Sort: " + ROM_SORT_LABELS[romSortByView[listView]];
    {
      const bool focus = focusArea == "tabs" && headIndex == (int)LIST_VIEWS.size() + 2, lit = (footFlash == 7 && nowMs() < footFlashUntil) || touchHolding(hx, cy - 4, sortW, tabH() + 8);
      gfx::rect(hx, cy, sortW, tabH(), lit ? col(C_ACCENT, 0.35f) : focus ? col(C_SEL) : Color{0, 0, 0, 0}, BTN_RADIUS, focus || lit ? 2 : 1, col(focus || lit ? C_ACCENT : C_LINE));
    }
    buttonTextMid(sortT, hx + (sortW - gfx::textWidth(sortT, BUB)) / 2, cy, tabH(), BUB, col(C_DIM));
    addHit(hx, cy - 4, sortW, tabH() + 8, [] { pressFooter(7); });
  }
  cy += tabRowH() + 10;
  // Columns from the right: Time Played, Last Played, Favourite.
  const float metadataW = 128;
  const float inner = barW() + 8;  // the scroll bar, inside the list on its right
  const float timeC = cx + gridW - inner - 18 - metadataW / 2;
  const float playedC = timeC - metadataW, favC = playedC - metadataW;
  cy += head;
  gfx::rect(cx, cy, gridW, listH, col(C_BG), 10, 1, col(C_LINE));
  // the list's column headings, inside it at its top (the grid has no columns)
  const float colHeadH = gridView || roms.empty() ? 0 : LIST_HEAD;
  if (colHeadH > 0) {
    const float hy = cy + 8;
    gfx::text("Title", cx + 22, hy, headText(), col(C_DIM), gfx::BOLD);  // (over the games' names)
    gfx::text("Time Played", timeC - gfx::textWidth("Time Played", headText(), gfx::BOLD) / 2, hy, headText(), col(C_DIM), gfx::BOLD);
    gfx::text("Last Played", playedC - gfx::textWidth("Last Played", headText(), gfx::BOLD) / 2, hy, headText(), col(C_DIM), gfx::BOLD);
    gfx::text("Favourite", favC - gfx::textWidth("Favourite", headText(), gfx::BOLD) / 2, hy, headText(), col(C_DIM), gfx::BOLD);
  }
  if (roms.empty()) {
    float ly = cy + 16;
    for (auto& l : emptyLines) { glyphText(l, cx + 16, ly, 17, col(C_TEXT)); ly += 17 * 1.45f; }
  } else if (gridView) {  // the grid: a cover and a title for each game
    const float gap = 14, areaX = cx + 12 + thickPad(), areaW = gridW - 24 - 2 * thickPad() - inner, areaY = cy + 12 + thickPad(), areaH = listH - 24 - 2 * thickPad();  // (room for a thick highlight border)
    const int cols = 4;
    const float tileW = floorf((areaW - (cols - 1) * gap) / cols), coverH = roundf(tileW / GRID_ASPECT), capH = 28, tileH = coverH + capH + gap;
    const int rows = std::max(1, (int)((areaH + gap) / tileH)), n = (int)roms.size(), totalRows = (n + cols - 1) / cols;
    gridCols = cols; gridRowsShown = rows;
    // The scroll position in pixels (UI units): a drag follows the finger, a flick glides on and slows, and the
    // D-pad or paging slides it (eased) until the highlighted game is in view.
    const float maxScroll = std::max(0.0f, totalRows * tileH - gap - areaH);
    static double scrollAt = 0;
    const double nowT = nowMs(), dt = scrollAt ? std::min(0.1, (nowT - scrollAt) / 1000.0) : 0;
    scrollAt = nowT;
    static int sbRow = -1, sbSet = -1;  // the scroll bar's row (it may move it)
    if (sbSet >= 0 && sbRow != sbSet) { gridScroll = gridScrollTo = sbRow * tileH; gridFlingV = 0; touchScrolled = true; }
    if (gridDragging && !touchIsDown) {  // the finger lifted: a quick one glides on
      gridDragging = false;
      if (fabsf(gridDragV) > 2) gridFlingV = gridDragV * 1.5f;
    }
    if (gridFlingV != 0) {
      gridScroll += gridFlingV * (float)(dt * 120); gridFlingV *= (float)pow(0.95, dt * 120);
      if (fabsf(gridFlingV) < 0.3f || gridScroll < 0 || gridScroll > maxScroll) gridFlingV = 0;
      gridScrollTo = gridScroll;
    }
    if (!touchScrolled && !gridDragging) {  // the highlighted game in view
      const float selTop = (selected / cols) * tileH, selBottom = selTop + tileH - gap;
      if (selTop < gridScrollTo) gridScrollTo = selTop;
      if (selBottom > gridScrollTo + areaH) gridScrollTo = selBottom - areaH;
    }
    gridScrollTo = std::max(0.0f, std::min(maxScroll, gridScrollTo));
    // A move of the highlighted game slides the grid in a fixed 0.12 s, slowing to a clean stop (no long creep at
    // the end); a new step during a slide carries on from where the grid is, so a held D-pad moves it steadily.
    static float slideFrom = 0, slideTo = 0; static double slideStart = 0;
    if (gridScrollTo != slideTo) { slideFrom = gridScroll; slideTo = gridScrollTo; slideStart = nowT; }
    if (!gridDragging && gridFlingV == 0) {
      const float u = (float)std::min(1.0, (nowT - slideStart) / 120.0), e = 1 - (1 - u) * (1 - u) * (1 - u);  // ease out
      gridScroll = slideFrom + (slideTo - slideFrom) * e;
    }
    gridScroll = std::max(0.0f, std::min(maxScroll, gridScroll));
    const int topRow = std::max(0, (int)(gridScroll / tileH));
    // (to whole screen pixels: a move steps by the same amount each frame, not 1 and 2 pixels in turn)
    const float scrollFrac = roundf((gridScroll - topRow * tileH) * UI_SCALE) / UI_SCALE;
    top = topRow * cols;
    addMoveHit(cx, cy, gridW, listH, [maxScroll](float, float dy) {  // drag: the grid follows the finger
      gridDragging = true; gridFlingV = 0; touchScrolled = true;
      gridScroll = std::max(0.0f, std::min(maxScroll, gridScroll - dy)); gridScrollTo = gridScroll;
      gridDragV = gridDragV * 0.5f - dy * 0.5f;
    });
    // inside the panel's border, clear of its rounded corners: no cover is ever drawn over it or outside
    gfx::clip((int)cx + 2, (int)cy + 4, (int)gridW - 4, (int)listH - 8);
    for (int r = 0; r <= rows + 1; r++) for (int c = 0; c < cols; c++) {  // (and the rows cut off at the panel's edges)
      const int idx = (topRow + r) * cols + c;
      if (idx >= n) break;
      const float tx = roundf(areaX + c * (tileW + gap)), ty = roundf((areaY + r * tileH - scrollFrac) * UI_SCALE) / UI_SCALE;
      const Rom& rom = roms[idx];
      const bool sel = idx == selected && (focusArea == "list" || focusArea == "buttons"), held = touchHolding(tx, ty, tileW, coverH + capH);
      gfx::Image* const im = coverFor(rom.name);
      {  // the highlight: hugging the cover's top (a cover shorter than its slot leaves no band above it), with room
         // for a thick border (drawn inward) so the cover never covers it
        float fTop = ty;
        if (im) { const float ia = (float)gfx::imageWidth(im) / gfx::imageHeight(im); fTop = roundf(ty + coverH - std::min(coverH, tileW / ia)); }
        const float m = 6 + thickPad(), fy = fTop - m, fh = ty + coverH + capH + 2 + thickPad() - fy;
        if ((sel && focusArea == "list") || held) gfx::rect(tx - m, fy, tileW + 2 * m, fh, col(C_SEL), 8, 2, col(C_ACCENT));
        else if (sel) gfx::rect(tx - m, fy, tileW + 2 * m, fh, Color{0, 0, 0, 0}, 8, 1, col(C_DIM));  // the game Play / Favourite act on
      }
      const string title = displayName(rom.name);
      float starX = tx + tileW - 30, starY = ty + 4;  // where a favourite's star goes: the cover's top right
      if (im) {  // fitted in its slot, standing on the slot's bottom
        const float ia = (float)gfx::imageWidth(im) / gfx::imageHeight(im);
        float dw = tileW, dh = tileW / ia;
        if (dh > coverH) { dh = coverH; dw = coverH * ia; }
        gfx::imageDraw(im, roundf(tx + (tileW - dw) / 2), roundf(ty + coverH - dh), roundf(dw), roundf(dh));
        starX = roundf(tx + (tileW - dw) / 2) + roundf(dw) - 30;
        starY = roundf(ty + coverH - dh + dh * STAR_TOP) + 3;  // (below a header strip on the cover, if it has one)
      } else if (!coverMissing(rom.name)) {  // still loading: a quiet empty slot (no flash of a title card)
        gfx::rect(tx, ty, tileW, coverH, col(C_PANEL, 0.45f), 6);
      } else {  // no art: the title on a card
        gfx::rect(tx, ty, tileW, coverH, col(C_PANEL), 6, 1, col(C_LINE));
        vector<string> ls = wrap(title, tileW - 16, 16);
        if (ls.size() > 5) ls.resize(5);
        float ly = ty + (coverH - ls.size() * 21.0f) / 2;
        for (auto& l : ls) { gfx::text(l, tx + (tileW - gfx::textWidth(l, 16)) / 2, ly, 16, col(C_DIM)); ly += 21; }
      }
      if (contains(favourites, rom.name)) {  // a favourite: a star in the corner
        gfx::imageDraw(starImage(), starX, starY, 26, 26);
      }
      {  // the title: a long one under the highlighted cover scrolls (after 1 s), as in the list
        const float cw = gfx::textWidth(title, rowSmall());
        static int capIdx = -1; static double capSince = 0;
        const bool lit = sel && focusArea == "list";
        if (lit && idx != capIdx) { capIdx = idx; capSince = nowMs(); }
        if (lit && cw > tileW) {
          const double over = cw - tileW, speed = 40, cycle = 1.0 + over / speed + 1.5;
          const double at = fmod((nowMs() - capSince) / 1000.0, cycle);
          const float off = at < 1.0 ? 0 : (float)std::min(over, (at - 1.0) * speed);
          // clip() replaces the grid clip, so intersect the title window with the grid first.
          const int gx = (int)cx + 2, gy = (int)cy + 4, gw = (int)gridW - 4, gh = (int)listH - 8;
          const int mx = (int)tx, my = (int)(ty + coverH), mw = (int)tileW, mh = (int)capH + 4;
          const int x0 = std::max(gx, mx), y0 = std::max(gy, my);
          const int x1 = std::min(gx + gw, mx + mw), y1 = std::min(gy + gh, my + mh);
          if (x1 > x0 && y1 > y0) {
            gfx::clip(x0, y0, x1 - x0, y1 - y0);
            textMid(title, tx - off, ty + coverH + 2, capH, rowSmall(), col(C_TEXT));
            gfx::clip(gx, gy, gw, gh);  // restore the grid clip for the remaining tiles
          }
        } else {
          const string cap = gfx::ellipsize(title, tileW, rowSmall());
          textMid(cap, tx + (tileW - gfx::textWidth(cap, rowSmall())) / 2, ty + coverH + 2, capH, rowSmall(), col(sel ? C_TEXT : C_DIM));
        }
      }
      addHit(tx, ty, tileW, coverH + capH, [idx] { if (focusArea == "list" && selected == idx) touchPress |= B_A; else { focusArea = "list"; selected = idx; } });
    }
    gfx::noClip();
    gfx::rect(cx, cy, gridW, listH, Color{0, 0, 0, 0}, 10, 1, col(C_LINE));  // the border again, over the covers
    for (int k = 1; k <= 2 * rows * cols; k++) {  // two pages above and below, decoded ahead (paging lands on covers ready)
      const int below = (topRow + rows) * cols + k - 1, above = topRow * cols - k;
      if (below < n) coverFor(roms[below].name);
      if (above >= 0) coverFor(roms[above].name);
    }
    coverFrame();
    sbRow = sbSet = topRow;
    scrollbar(cx + gridW - barW() - 6, cy + 6, listH - 12, totalRows, rows, topRow, &sbRow);
  } else {
    addHit(cx, cy, gridW, listH, nullptr, [VIS](int rows) {  // drag: the page scrolls
      top = std::max(0, std::min(std::max(0, (int)roms.size() - VIS), top + rows)); touchScrolled = true;
    });
    gfx::clip((int)cx, (int)cy, (int)gridW, (int)listH);
    for (int i = 0; i < VIS && top + i < (int)roms.size(); i++) {
      const Rom& r = roms[top + i];
      float ry = cy + 6 + colHeadH + i * ROW_H, rx = cx + 6, rw = gridW - 12 - inner;
      bool active = (top + i == selected && focusArea == "list") || touchHolding(cx + 6, cy + 6 + colHeadH + i * ROW_H, gridW - 12 - inner, ROW_H);
      if (active) { gfx::rect(rx, ry, rw, ROW_H, col(C_SEL), 6); gfx::rect(rx, ry, 4, ROW_H, col(C_ACCENT), 2); }
      else if (top + i == selected && focusArea == "buttons") gfx::rect(rx, ry, 4, ROW_H, col(C_DIM), 2);  // the game Play / Favourite act on
      {  // tap: select, then start; the Favourite column toggles the mark
        const int idx = top + i; const string nm = r.name;
        addHit(rx, ry, rw, ROW_H, [idx] { if (focusArea == "list" && selected == idx) touchPress |= B_A; else { focusArea = "list"; selected = idx; } });
        addHit(favC - metadataW / 2, ry, metadataW, ROW_H, [nm, idx] { focusArea = "list"; selected = idx; toggleFavourite(nm); });
      }
      bool fav = contains(favourites, r.name);
      string played = playLabel(r.name);
      if (!played.empty()) textMid(played, timeC - gfx::textWidth(played, rowSmall()) / 2, ry, ROW_H, rowSmall(), col(C_DIM));
      if (fav) {  // a star, centred in the column and the row
        const float sz = touchControls ? 30 : 26;
        gfx::imageDraw(starImage(), roundf(favC - sz / 2), roundf(ry + (ROW_H - sz) / 2), sz, sz);
      }
      const string& date = lastPlayedLabel(r.name);
      if (!date.empty()) textMid(date, playedC - gfx::textWidth(date, rowSmall()) / 2, ry, ROW_H, rowSmall(), col(C_DIM));
      {  // the title: a long one on the highlighted row scrolls (after 1 s) to show the rest
        const string title = displayName(r.name);
        const float avail = favC - metadataW / 2 - rx - 28, tw = gfx::textWidth(title, rowText());
        static int marqueeRow = -1; static double marqueeSince = 0;
        if (active && top + i != marqueeRow) { marqueeRow = top + i; marqueeSince = nowMs(); }
        if (active && tw > avail) {
          const double over = tw - avail, speed = 40;  // UI units per second
          const double cycle = 1.0 + over / speed + 1.5;  // wait, scroll, rest at the end
          const double at = fmod((nowMs() - marqueeSince) / 1000.0, cycle);
          const float off = at < 1.0 ? 0 : (float)std::min(over, (at - 1.0) * speed);
          gfx::clip((int)(rx + 16), (int)ry, (int)avail, (int)ROW_H);
          textMid(title, rx + 16 - off, ry, ROW_H, rowText(), col(C_TEXT));
          gfx::noClip();
          gfx::clip((int)cx, (int)cy, (int)gridW, (int)listH);  // (the list's own clip again)
        } else textMid(gfx::ellipsize(title, avail, rowText()), rx + 16, ry, ROW_H, rowText(), col(C_TEXT));
      }
    }
    gfx::noClip();
    scrollbar(cx + gridW - barW() - 6, cy + 6 + colHeadH, listH - 12 - colHeadH, (int)roms.size(), VIS, top, &top);
  }
  if (auto& ba = boxart::status(); ba.running || optRunning) {  // a box art download, or its optimising: how far, a badge in the list's bottom right
    const int tot = ba.running ? ba.total.load() : optTotal.load(), dn = ba.running ? ba.done.load() : optDone.load();
    const string t = ba.running ? "Box art " + std::to_string(std::min(tot, dn + 1)) + " / " + std::to_string(tot) : optimiseProgress();
    const float bw = 90, tw = gfx::textWidth(t, headText(), gfx::BOLD), w = 14 + tw + 12 + bw + 14, h = 34;
    const float bx = roundf(cx + gridW - barW() - 18 - w), by = roundf(cy + listH - 10 - h);
    gfx::rect(bx, by, w, h, col(C_PANEL, 0.96f), 8, 1, col(C_LINE));
    textMid(t, bx + 14, by, h, headText(), col(C_ACCENT), gfx::BOLD);
    const float rx = bx + 14 + tw + 12, ry = roundf(by + h / 2 - 3);
    gfx::rect(rx, ry, bw, 6, col(C_LINE), 3);
    if (tot > 0) gfx::rect(rx, ry, std::max(6.0f, bw * dn / tot), 6, col(C_ACCENT), 3);
  }
  if (detailsPanel) drawArtPanel(cx + gridW + 16, cy, ART_W, listH, selected < (int)roms.size() ? &roms[selected] : nullptr);
  cy += listH + 12;
  // Footer: button legends, right-aligned, each one place and one size
  const bool hasGame = selected < (int)roms.size();
  const vector<Legend> legends = {
      {"{A}", "Play", [] { if (selected < (int)roms.size()) pressFooter(0); }, false},
      {"-", "Favourite", [] { if (selected < (int)roms.size()) pressFooter(1); }, false},
      {"+", "Search", [] { pressFooter(2); }, false},
      {"{Y}", "Refresh", [] { pressFooter(4); }, false},
      {"{X}", "Settings", [] { pressFooter(3); }, false},
      {"LS", "Sort", [] { pressFooter(7); }, false},
      {"RS", "View", [] { pressFooter(9); }, false},
      {"{B}", exitArmed ? "Confirm exit" : "Exit", [] { pressFooter(5); }, exitArmed != 0}};
  // Each legend is as wide as its longest label (a label change never moves anything); the same
  // space before, between and after them, so the row is evenly spaced and centred on the game list.
  float sumW = 0; for (float w : fw) sumW += w;
  const float g = std::max(4.0f + thickPad(), (listInnerW - sumW) / (legends.size() + 1));
  const float ly = roundf(cy + (footH - btnH()) / 2 + 2);
  float lx0 = cx + g;
  for (size_t i = 0; i < legends.size(); i++) {
    const Legend& L = legends[i];
    const bool dim = (i == 0 || i == 1) && !hasGame;
    const float bw = fw[i], lx = roundf(lx0);
    lx0 += bw + g;
    const bool focus = focusArea == "buttons" && btnIndex == (int)i, flash = (footFlash == FOOT_IDS[i] && nowMs() < footFlashUntil) || touchHolding(lx - g / 2, ly - 4, bw + g, btnH() + 8);
    gfx::rect(lx, ly, bw, btnH(), flash ? col(C_ACCENT) : focus || L.lit ? col(C_SEL) : col(C_BG), BTN_RADIUS, focus ? 2 : 1,
              col(flash || focus || L.lit ? C_ACCENT : C_LINE));
    const string label = gfx::ellipsize(L.label, bw - 30 - 10 - 16 - 2 * thickPad(), BTN_TEXT);  // (fits: the buttons shrink to fit the row)
    const float kw = 30, kx = lx + (bw - (kw + 10 + gfx::textWidth(label, BTN_TEXT))) / 2, ky = ly + (btnH() - kw) / 2;
    const string k = L.key;
    // the theme's colour for this face button (Retro Colour), if it has one
    const int fi = k == "{A}" ? 0 : k == "{B}" ? 1 : k == "{X}" ? 2 : k == "{Y}" ? 3 : -1;
    const gfx::Color keyInk = keyInkOf(fi);
    const Color keyFill = keyFillOf(fi, dim);
    if (k[0] == '{' && singleJoyConConnected) {
      gfx::rect(kx, ky, kw, kw, keyFill, kw / 2);
      drawFaceGlyph(glyphToken(k, 0), kx + (kw - glyphWidth(20)) / 2, ky + (kw - 20 * 1.25f) / 2, 20, keyInk);
    } else {  // the circle and its letter as one: the letter exactly in the middle
      const string t = k[0] == '{' ? string(1, k[1]) : k;
      gfx::badge(t, kx, ky, kw, kw, kw / 2, keyFill, t.size() > 1 ? 13 : 18, keyInk, gfx::BOLD);
    }
    buttonTextMid(label, kx + kw + 10, ly, btnH(), BTN_TEXT, flash ? col(C_PANEL) : col(dim ? C_DIM : L.lit ? C_ACCENT : C_TEXT));
    addHit(lx - g / 2, ly - 4, bw + g, btnH() + 8, L.tap);
  }
}

