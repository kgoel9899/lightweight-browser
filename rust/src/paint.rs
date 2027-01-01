//! Drawing the window: tabs, toolbar, address bar, bookmarks and the new tab page.
//! Everything clickable is noted in `hots` as it's drawn.
use windows::Win32::Foundation::RECT;
use windows::Win32::Graphics::Gdi::{HDC, InflateRect};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::UI::WindowsAndMessaging::IsZoomed;

use crate::app::{NAME, app};
use crate::gfx::*;
use crate::last::Part;
use crate::omnibox::Kind;
use crate::tabs::TabState;
use crate::util::*;
use crate::window::{Hit, Hot, Window};
use crate::{adblock, extensions, pages, passwords};

impl Window {
    fn hot_spot(&self, r: RECT, h: Hit, i: usize) {
        self.hots.borrow_mut().push(Hot { r, h, i });
    }
    fn is_hot(&self, h: Hit, i: usize) -> bool {
        let d = self.down.get().0;
        self.hot.get() == (h, i) && (d == Hit::None || d == h)
    }

    pub fn paint(&self, dc: HDC) {
        self.hots.borrow_mut().clear();
        let g = Canvas::new(dc);
        if !self.full.get() {
            self.paint_strip(&g);
            self.paint_toolbar(&g);
        }
        let (c, t) = (self.content(), self.active());
        if t.as_ref().is_some_and(|t| t.crashed.get()) {
            self.paint_crash(&g, c);
        } else if t.is_some_and(|t| t.state.get() == TabState::Empty) {
            self.paint_new_tab(&g, c);
        } else {
            g.fill(c, self.theme.get().page);
        }
        if self.find.open.get() {
            self.paint_find(&g);
        }
    }

    // ------------------------------------------------------------ the tab strip

    fn paint_strip(&self, g: &Canvas) {
        let (th, f, w) = (self.theme.get(), self.fonts.get(), self.client().right);
        let s = |v| self.s(v);
        let sh = self.strip_h();
        g.fill(rect(0, 0, w, sh), th.frame);
        let bw = s(46);
        let zoomed = unsafe { IsZoomed(self.hwnd()) }.as_bool();
        for (n, h, ic) in [(1, Hit::Close, Ic::Close), (2, Hit::Max, if zoomed { Ic::Restore } else { Ic::Max }), (3, Hit::Min, Ic::Min)] {
            let r = rect(w - n * bw, 0, w - (n - 1) * bw, sh - s(2));
            let hot = self.is_hot(h, 0);
            if hot {
                g.fill(r, if h == Hit::Close { rgb(196, 43, 28) } else { th.hover });
            }
            g.icon(ic, r, s(16), if hot && h == Hit::Close { WHITE } else { th.text }, 1.1);
            self.hot_spot(r, h, 0);
        }

        let mut x0 = s(8);
        let active = self.active();
        if self.popup {
            let title = active.map(|t| t.title()).filter(|t| !t.is_empty()).unwrap_or(NAME.into());
            return g.text(&title, rect(s(14), 0, w - 3 * bw - s(8), sh), th.text, f.normal, Align::Left);
        }
        if self.incognito {
            g.icon(Ic::Ghost, rect(x0, 0, x0 + s(26), sh), s(18), th.accent, 1.3);
            x0 += s(32);
        }
        let tabs = self.tabs.borrow().clone();
        let n = tabs.len() as i32;
        let (pin_w, right, plus) = (s(42), w - 3 * bw - s(12), s(32));
        let pins = tabs.iter().filter(|t| t.pinned.get()).count() as i32;
        let room = right - x0 - plus - pins * pin_w;
        let tab_w = if n > pins { (room / (n - pins)).min(s(236)).max(s(46)) } else { s(236) };
        self.tab_w.set(tab_w);
        let width = |i: usize| if tabs[i].pinned.get() { pin_w } else { tab_w };
        let (total, vis) = (pins * pin_w + (n - pins) * tab_w, right - x0 - plus);
        let front = active.and_then(|t| self.index(&t));
        let mut scroll = self.tab_scroll.get();
        if let Some(front) = front {
            // Keep the tab in front in view when there are more than fit.
            if !self.dragging.get() && total > vis && self.hot.get().0 != Hit::Tab {
                let ax: i32 = (0..front).map(width).sum();
                scroll = scroll.min(ax).max(ax + tab_w - vis);
            }
        }
        scroll = scroll.min(total - vis).max(0);
        self.tab_scroll.set(scroll);

        let mut x = x0 - scroll;
        g.clipped(x0, 0, vis, sh, || {
            let dragged = self.dragging.get().then_some(self.down.get().1).filter(|i| *i < tabs.len());
            for i in 0..tabs.len() {
                if Some(i) != dragged {
                    self.paint_tab(g, i, x, width(i), Some(i) == front, false);
                }
                x += width(i);
            }
            if let Some(i) = dragged {
                let at = self.drag_x.get().min(x0 - scroll + total - tab_w).max(x0 - scroll);
                self.paint_tab(g, i, at, width(i), Some(i) == front, true);
            }
        });
        let px = x.min(x0 + vis) + s(3);
        let r = rect(px, s(6), px + s(28), s(34));
        if self.is_hot(Hit::NewTab, 0) {
            g.round(r, s(14), th.hover);
        }
        g.icon(Ic::Plus, r, s(15), th.text, 1.4);
        self.hot_spot(rect(r.left, 0, r.right, sh), Hit::NewTab, 0);
    }

    fn paint_tab(&self, g: &Canvas, i: usize, x: i32, tw: i32, act: bool, floating: bool) {
        let (th, s) = (self.theme.get(), |v| self.s(v));
        let (t, next_plain) = {
            let l = self.tabs.borrow();
            let next = l.get(i + 1).is_some_and(|n| self.active().is_none_or(|a| a.id != n.id));
            (l[i].clone(), next && self.hot.get() != (Hit::Tab, i + 1))
        };
        let r = rect(x, 0, x + tw - s(2), self.strip_h()); // up to the edge, so that a pointer pushed to the top of the screen hits it
        let hot = [Hit::Tab, Hit::TabClose, Hit::TabSound].into_iter().any(|h| self.is_hot(h, i));
        if act {
            g.round_top(r, s(9), th.toolbar);
        } else if hot || floating {
            g.round(rect(r.left + s(2), r.top + s(2), r.right - s(2), r.bottom - s(4)), s(7), th.tab_hover);
        } else if next_plain {
            g.fill(rect(r.right - s(1), r.top + s(9), r.right, r.bottom - s(10)), if th.dark { th.line } else { rgb(172, 186, 183) });
        }
        let pinned = t.pinned.get();
        let resting = matches!(t.state.get(), TabState::Asleep | TabState::Freed);
        let small = tw < s(76);
        let ix = if pinned {
            r.left + (tw - s(2) - s(16)) / 2
        } else if small && act {
            -1000 // only room for the close button
        } else {
            r.left + s(11)
        };
        let iy = r.top + (r.bottom - r.top - s(16)) / 2;
        let ir = rect(ix, iy, ix + s(16), iy + s(16));
        if t.loading.get() {
            g.spinner(ix + s(1), iy + s(1), s(13), s(2), th.line, th.accent, ((unsafe { GetTickCount64() } / 3) % 360) as f32);
        } else if t.state.get() == TabState::Empty || pages::is_own(&t.url.borrow()) {
            g.icon(Ic::Feather, ir, s(15), th.accent, 1.5);
        } else if let Some(p) = &*t.icon.borrow() {
            p.draw(g.dc, ix, iy, s(16), if resting && !act { 130 } else { 255 });
        } else {
            g.icon(Ic::Page, ir, s(15), th.dim, 1.2);
        }
        let mut end = r.right - s(10);
        if !pinned && (act || (hot && !small) || tw > s(110)) {
            let cr = rect(r.right - s(27), iy - s(2), r.right - s(7), iy + s(18));
            if self.is_hot(Hit::TabClose, i) {
                g.round(cr, s(10), th.hover);
            }
            g.icon(Ic::Close, cr, s(14), if act { th.text } else { th.dim }, 1.3);
            self.hot_spot(cr, Hit::TabClose, i);
            end = cr.left - s(2);
        }
        if (t.audible.get() || t.muted.get()) && !small {
            let ar = if pinned { rect(r.right - s(16), r.top + s(2), r.right - s(2), r.top + s(16)) } else { rect(end - s(20), iy - s(2), end, iy + s(18)) };
            if self.is_hot(Hit::TabSound, i) {
                g.round(ar, s(4), th.hover);
            }
            g.icon(if t.muted.get() { Ic::Mute } else { Ic::Sound }, ar, s(if pinned { 11 } else { 14 }), th.dim, 1.5);
            if !pinned {
                self.hot_spot(ar, Hit::TabSound, i);
                end = ar.left - s(2);
            }
        }
        if !pinned && tw > s(60) && !(small && act) {
            let (title, url) = (t.title.borrow(), t.url.borrow());
            let text = if !title.is_empty() { title.clone() } else if url.is_empty() { "New tab".into() } else { pretty_url(&url) };
            g.text(&text, rect(ix + s(24), r.top, end, r.bottom), if resting && !act { th.dim } else { th.text }, self.fonts.get().normal, Align::Left);
        }
        self.hot_spot(r, Hit::Tab, i);
    }

    // ------------------------------------------------------------ toolbar and address bar

    fn paint_toolbar(&self, g: &Canvas) {
        let (th, f, w) = (self.theme.get(), self.fonts.get(), self.client().right);
        let s = |v| self.s(v);
        let (ty, thh) = (self.strip_h(), self.tool_h());
        g.fill(rect(0, ty, w, ty + thh + self.bar_h()), th.toolbar);
        let by = ty + (thh - s(32)) / 2;
        let (set, t) = (app().set.borrow().clone(), self.active());
        let mut x = s(8);
        if !self.popup {
            let mut button = |h: Hit, ic: Ic, on: bool| {
                let r = rect(x, by, x + s(32), by + s(32));
                if on && self.is_hot(h, 0) {
                    g.round(r, s(16), th.hover);
                }
                let off = if th.dark { rgb(96, 102, 106) } else { rgb(184, 192, 190) };
                g.icon(ic, r, s(17), if on { th.text } else { off }, 1.45);
                self.hot_spot(r, if on { h } else { Hit::None }, 0);
                x += s(34);
            };
            let web = t.as_ref().and_then(|t| t.web());
            let can_back = web.as_ref().is_some_and(|w| get_bool(|p| unsafe { w.CanGoBack(p) })) || t.as_ref().is_some_and(|t| !t.back.borrow().is_empty());
            let can_forward = web.as_ref().is_some_and(|w| get_bool(|p| unsafe { w.CanGoForward(p) })) || t.as_ref().is_some_and(|t| !t.forward.borrow().is_empty());
            button(Hit::Back, Ic::Back, can_back);
            button(Hit::Forward, Ic::Forward, can_forward);
            button(Hit::Reload, if t.as_ref().is_some_and(|t| t.loading.get()) { Ic::Stop } else { Ic::Reload }, t.as_ref().is_some_and(|t| t.state.get() != TabState::Empty));
            if set.home_button {
                button(Hit::Home, Ic::Home, true);
            }
        }

        let mut rx = w - s(8);
        if !self.popup {
            let mut button = |h: Hit, i: usize, width: i32| {
                let r = rect(rx - width, by, rx, by + s(32));
                if self.is_hot(h, i) {
                    g.round(r, s(16), th.hover);
                }
                self.hot_spot(r, h, i);
                rx -= width + s(2);
                r
            };
            g.icon(Ic::Dots, button(Hit::Menu, 0, s(32)), s(17), th.text, 1.5);
            let r = button(Hit::Avatar, 0, s(32));
            if self.incognito {
                g.icon(Ic::Ghost, r, s(19), th.accent, 1.2);
            } else {
                let q = rect(r.left + s(5), r.top + s(5), r.right - s(5), r.bottom - s(5));
                g.round(q, s(11), profile_color(self.profile.color));
                let initial = self.profile.name.borrow().chars().next().map_or("?".into(), |c| c.to_uppercase().to_string());
                g.text(&initial, q, WHITE, f.bold, Align::Center);
            }
            let mb = app().memory_mb.get();
            if set.show_memory && mb > 0 && w > s(620) {
                let m = mem_text(mb);
                let r = button(Hit::Memory, 0, g.text_width(&m, f.small) + s(16));
                g.text(&m, r, th.dim, f.small, Align::Center);
            }
            if !self.incognito {
                g.icon(Ic::Puzzle, button(Hit::Puzzle, 0, s(32)), s(17), th.text, 1.3);
                let exts = self.profile.exts.borrow();
                let mut room = (w - s(620)) / s(34);
                for (i, e) in exts.iter().enumerate().rev().filter(|(_, e)| e.pinned && e.enabled) {
                    room -= 1;
                    if room < 0 {
                        break;
                    }
                    let r = button(Hit::Ext, i, s(32));
                    match &e.picture {
                        Some(p) => p.draw(g.dc, r.left + s(7), r.top + s(7), s(18), 255),
                        None => g.text(&clip(&e.name, 1), r, th.text, f.bold, Align::Center),
                    }
                }
            }
        }
        let pill = if self.popup { rect(s(8), ty + s(2), w - s(8), ty + s(32)) } else { rect(x + s(2), ty + (thh - s(34)) / 2, rx - s(4), ty + (thh - s(34)) / 2 + s(34)) };
        self.paint_address(g, pill);
        if self.bar_h() > 0 {
            self.paint_bookmarks(g, ty + thh);
        }
        g.fill(rect(0, self.top_h() - 1, w, self.top_h()), th.line);
    }

    fn paint_address(&self, g: &Canvas, pill: RECT) {
        let (th, f, s) = (self.theme.get(), self.fonts.get(), |v| self.s(v));
        let t = self.active();
        let url = t.as_ref().map(|t| t.url()).unwrap_or_default();
        if self.omni.in_edit.get() {
            g.round(pill, s(17), th.accent);
            let mut inner = pill;
            let _ = unsafe { InflateRect(&mut inner, -s(2), -s(2)) };
            g.round(inner, s(15), if th.dark { th.pill } else { WHITE });
        } else {
            g.round(pill, s(17), if self.is_hot(Hit::Address, 0) { th.pill_hover } else { th.pill });
        }
        let lr = rect(pill.left + s(4), pill.top, pill.left + s(32), pill.bottom);
        let host = url_host(&url);
        let on_new_tab = t.is_some_and(|t| t.state.get() == TabState::Empty);
        match url_scheme(&url).as_str() {
            _ if on_new_tab || self.omni.editing.get() => g.icon(Ic::Search, lr, s(15), th.dim, 1.4),
            "https" => g.icon(Ic::Lock, lr, s(14), th.dim, 1.4),
            "http" if host != "localhost" && !host.starts_with("127.") => g.icon(Ic::Warn, lr, s(15), th.danger, 1.3),
            "feather" => g.icon(Ic::Feather, lr, s(15), th.accent, 1.5),
            _ => g.icon(Ic::Page, lr, s(14), th.dim, 1.3),
        }
        self.address_end.set(pill.right - s(4));
        if !self.popup && !url.is_empty() {
            let right = pill.right - s(4);
            let r = rect(right - s(28), pill.top + s(3), right, pill.bottom - s(3));
            if self.is_hot(Hit::Star, 0) {
                g.round(r, s(14), th.hover);
            }
            let saved = self.profile.bookmarks.borrow().find_url(&url).is_some();
            g.icon(if saved { Ic::StarFull } else { Ic::Star }, r, s(16), if saved { th.accent } else { th.dim }, 1.3);
            self.hot_spot(r, Hit::Star, 0);
            self.address_end.set(r.left - s(4));
            let mut right = r.left - s(4);
            if !self.incognito && passwords::has(&self.profile, &url) {
                let q = rect(right - s(28), r.top, right, r.bottom);
                if self.is_hot(Hit::Key, 0) {
                    g.round(q, s(14), th.hover);
                }
                g.icon(Ic::Key, q, s(16), th.accent, 1.4);
                self.hot_spot(q, Hit::Key, 0);
                self.address_end.set(q.left);
                right = q.left - s(4);
            }
            let id = if self.incognito { String::new() } else { extensions::store_id(&url) };
            if !id.is_empty() {
                let have = self.profile.exts.borrow().iter().any(|e| e.id == id);
                let text = if have { "Added to Feather" } else { "Add to Feather" };
                let q = rect(right - g.text_width(text, f.bold) - s(24), pill.top + s(4), right, pill.bottom - s(4));
                g.round(q, s(13), if have { th.hover } else { th.accent });
                g.text(text, q, if have { th.dim } else { th.on_accent() }, f.bold, Align::Center);
                self.hot_spot(q, if have { Hit::None } else { Hit::Store }, 0);
                self.address_end.set(q.left);
            } else if !self.incognito && url.starts_with("http") && app().set.borrow().adblock {
                let q = rect(right - s(28), r.top, right, r.bottom);
                if self.is_hot(Hit::Shield, 0) {
                    g.round(q, s(14), th.hover);
                }
                let off = adblock::allowed(&url);
                g.icon(if off { Ic::ShieldOff } else { Ic::Shield }, q, s(16), if off { th.dim } else { th.accent }, 1.3);
                self.hot_spot(q, Hit::Shield, 0);
                self.address_end.set(q.left);
            }
        }
        self.hot_spot(lr, Hit::Lock, 0);
        self.hot_spot(pill, Hit::Address, 0);
    }

    fn paint_bookmarks(&self, g: &Canvas, y: i32) {
        let (th, f, w) = (self.theme.get(), self.fonts.get(), self.client().right);
        let s = |v| self.s(v);
        let bh = self.bar_h();
        let marks = self.profile.bookmarks.borrow();
        let kids = &marks.bar.kids;
        if kids.is_empty() {
            return g.text("Bookmarks you add appear here. Press Ctrl+D on a page to add it.", rect(s(14), y, w - s(14), y + bh - s(4)), th.dim, f.normal, Align::Left);
        }
        let mut x = s(10);
        for (i, b) in kids.iter().enumerate() {
            let tw = if b.title.is_empty() { 0 } else { g.text_width(&b.title, f.normal).min(s(150)) + s(6) };
            let bw = s(32) + tw;
            if x + bw > w - s(40) {
                let r = rect(w - s(36), y + s(2), w - s(8), y + bh - s(4));
                if self.hot.get().0 == Hit::BookmarkMore {
                    g.round(r, s(6), th.hover);
                }
                g.icon(Ic::More, r, s(14), th.text, 1.5);
                return self.hot_spot(r, Hit::BookmarkMore, i);
            }
            let r = rect(x, y + s(1), x + bw, y + bh - s(5));
            if self.is_hot(Hit::Bookmark, i) {
                g.round(r, s(13), th.hover);
            }
            match if b.folder { None } else { self.profile.icon_for(&b.url) } {
                Some(p) => p.draw(g.dc, x + s(8), (r.top + r.bottom - s(16)) / 2, s(16), 255),
                None => g.icon(if b.folder { Ic::Folder } else { Ic::Page }, rect(x + s(8), r.top, x + s(24), r.bottom), s(14), th.dim, 1.3),
            }
            g.text(&b.title, rect(x + s(29), r.top, r.right - s(5), r.bottom), th.text, f.normal, Align::Left);
            self.hot_spot(r, Hit::Bookmark, i);
            x += bw + s(2);
        }
    }

    fn paint_find(&self, g: &Canvas) {
        let (th, f, w) = (self.theme.get(), self.fonts.get(), self.client().right);
        let s = |v| self.s(v);
        let (y, end) = (self.top_h() - self.find_h(), self.top_h() - 1);
        g.fill(rect(0, y, w, end), th.toolbar);
        g.fill(rect(0, end, w, end + 1), th.line);
        let b = rect(s(10), y + s(5), s(10) + self.find_w(), end - s(5));
        g.round(b, s(14), th.pill);
        g.icon(Ic::Search, rect(b.left + s(2), b.top, b.left + s(30), b.bottom), s(14), th.dim, 1.4);
        let n = self.find.count.get();
        if !self.find_text().is_empty() {
            let text = if n > 0 { format!("{}/{n}", self.find.at.get().max(1)) } else { "0/0".into() };
            g.text(&text, rect(b.right - s(62), b.top, b.right - s(6), b.bottom), if n > 0 { th.dim } else { th.danger }, f.small, Align::Center);
        }
        let mut x = b.right + s(6);
        for (h, arrow) in [(Hit::FindPrevious, "↑"), (Hit::FindNext, "↓"), (Hit::FindClose, "")] {
            let r = rect(x, y + s(5), x + s(30), end - s(4));
            if self.is_hot(h, 0) {
                g.round(r, s(14), th.hover);
            }
            if arrow.is_empty() {
                g.icon(Ic::Close, r, s(15), th.text, 1.3);
            }
            g.text(arrow, r, if n > 0 { th.text } else { th.dim }, f.edit, Align::Center);
            self.hot_spot(r, h, 0);
            x += s(32);
        }
    }

    // ------------------------------------------------------------ the page area

    /// The new tab page. It is part of the window, so an empty tab costs no engine memory.
    fn paint_new_tab(&self, g: &Canvas, c: RECT) {
        let (th, f, s) = (self.theme.get(), self.fonts.get(), |v| self.s(v));
        g.fill(c, th.page);
        let (w, cx) = (c.right - c.left, (c.left + c.right) / 2);
        let mut y = c.top + s(24).max((c.bottom - c.top) / 7);
        if self.incognito {
            g.icon(Ic::Ghost, rect(cx - s(32), y, cx + s(32), y + s(64)), s(56), th.accent, 1.1);
            y += s(84);
            g.text("Incognito window", rect(c.left, y, c.right, y + s(44)), th.text, f.big, Align::Center);
            y += s(60);
            for line in [
                "Feather won't keep your history, cookies or site data from this window once it's closed.",
                "Files you download and bookmarks you add are kept.",
                "Your employer or school, internet provider and the sites you visit can still see what you do.",
            ] {
                g.text(line, rect(c.left + s(20), y, c.right - s(20), y + s(24)), th.dim, f.normal, Align::Center);
                y += s(26);
            }
            return;
        }
        let x = cx - (g.text_width(NAME, f.big) + s(46)) / 2;
        g.icon(Ic::Feather, rect(x, y, x + s(38), y + s(44)), s(34), th.accent, 1.5);
        g.text(NAME, rect(x + s(46), y, c.right, y + s(44)), th.text, f.big, Align::Left);
        y += s(68);
        let bw = s(560).min(w - s(48));
        let b = rect(cx - bw / 2, y, cx + bw / 2, y + s(46));
        g.round(b, s(23), if self.is_hot(Hit::NewTabSearch, 0) { th.pill_hover } else { th.pill });
        g.icon(Ic::Search, rect(b.left + s(6), b.top, b.left + s(44), b.bottom), s(17), th.dim, 1.4);
        let text = format!("Search {} or type a web address", app().set.borrow().search_name);
        g.text(&text, rect(b.left + s(48), b.top, b.right - s(16), b.bottom), th.dim, f.edit, Align::Left);
        self.hot_spot(b, Hit::NewTabSearch, 0);
        y = b.bottom + s(34);

        let top: Vec<String> = self.profile.history.borrow().top(8).iter().map(|v| v.url.clone()).collect();
        let (tw, tile_h) = (s(112), s(104));
        let per = ((w - s(20)) / tw).clamp(1, 4);
        let n = top.len() as i32;
        let mut shown = vec![];
        for (i, url) in top.into_iter().enumerate() {
            let (row, col) = (i as i32 / per, i as i32 % per);
            let x = cx - per.min(n - row * per) * tw / 2 + col * tw;
            let y = y + row * tile_h;
            if y + tile_h > c.bottom {
                break;
            }
            let r = rect(x + s(3), y, x + tw - s(3), y + tile_h - s(6));
            if self.is_hot(Hit::Tile, i) {
                g.round(r, s(8), th.hover);
            }
            let circle = rect(x + tw / 2 - s(24), y + s(12), x + tw / 2 + s(24), y + s(60));
            g.round(circle, s(24), th.pill);
            let host = url_host(&url);
            let host = host.strip_prefix("www.").unwrap_or(&host);
            match self.profile.icon_for(&url) {
                Some(p) => p.draw(g.dc, x + tw / 2 - s(12), y + s(24), s(24), 255),
                None => g.text(&first_upper(&clip(host, 1)), circle, th.accent, f.bold, Align::Center),
            }
            g.text(host, rect(r.left + s(4), y + s(66), r.right - s(4), y + s(90)), th.text, f.normal, Align::Center);
            self.hot_spot(r, Hit::Tile, i);
            shown.push(url);
        }
        self.tiles.replace(shown);
    }

    fn paint_crash(&self, g: &Canvas, c: RECT) {
        let (th, f, s) = (self.theme.get(), self.fonts.get(), |v| self.s(v));
        g.fill(c, th.page);
        let (cx, y) = ((c.left + c.right) / 2, c.top + (c.bottom - c.top) / 3);
        g.text("This page stopped working", rect(c.left, y, c.right, y + s(44)), th.text, f.big, Align::Center);
        g.text("It ran out of memory or crashed. Your other tabs are fine.", rect(c.left, y + s(52), c.right, y + s(76)), th.dim, f.normal, Align::Center);
        let b = rect(cx - s(60), y + s(96), cx + s(60), y + s(132));
        g.round(b, s(18), th.accent);
        g.text("Reload", b, th.on_accent(), f.bold, Align::Center);
        self.hot_spot(b, Hit::Retry, 0);
    }

    /// The popup that offers last time's tabs.
    pub fn paint_offer(&self, dc: HDC, r: RECT) {
        let (th, f, o, s) = (self.theme.get(), self.fonts.get(), &self.offer, |v| self.s(v));
        let (g, n, yes, no) = (Canvas::new(dc), crate::last::count(), o.yes.get(), o.no.get());
        g.fill(r, th.line);
        g.round(rect(1, 1, r.right - 1, r.bottom - 1), s(8), if th.dark { th.toolbar } else { WHITE });
        g.text("Reopen your tabs?", rect(s(18), s(10), no.left, s(36)), th.text, f.bold, Align::Left);
        let text = if n == 1 { "You had 1 tab open last time.".into() } else { format!("You had {n} tabs open last time.") };
        g.text(&text, rect(s(18), s(38), r.right - s(18), s(62)), th.dim, f.normal, Align::Left);
        if o.hot.get() == Part::No {
            g.round(no, s(14), th.hover);
        }
        g.icon(Ic::Close, no, s(15), th.text, 1.3);
        g.round(yes, s(16), if o.hot.get() == Part::Yes { th.accent_hot() } else { th.accent });
        g.text("Reopen", yes, th.on_accent(), f.bold, Align::Center);
    }

    /// The list of suggestions under the address bar.
    pub fn paint_list(&self, dc: HDC, r: RECT) {
        let (th, f, s) = (self.theme.get(), self.fonts.get(), |v| self.s(v));
        let g = Canvas::new(dc);
        g.fill(r, if th.dark { th.toolbar } else { WHITE });
        let rh = s(36);
        for (i, k) in self.omni.list.borrow().iter().enumerate() {
            let y = s(6) + i as i32 * rh;
            let q = rect(s(6), y, r.right - s(6), y + rh);
            if i == self.omni.picked.get() {
                g.round(q, s(8), th.hover);
            }
            match if k.kind == Kind::Search { None } else { self.profile.icon_for(&k.url) } {
                Some(p) => p.draw(dc, q.left + s(10), y + (rh - s(16)) / 2, s(16), 255),
                None => {
                    let ic = match k.kind {
                        Kind::Search => Ic::Search,
                        Kind::Bookmark => Ic::Star,
                        Kind::History => Ic::Clock,
                        _ => Ic::Page,
                    };
                    g.icon(ic, rect(q.left + s(4), y, q.left + s(32), y + rh), s(15), th.dim, 1.4);
                }
            }
            let x = q.left + s(38);
            let room = q.right - s(10) - x;
            let tw = g.text_width(&k.text, f.normal).min(if k.detail.is_empty() { room } else { room * 3 / 5 });
            g.text(&k.text, rect(x, y, x + tw + s(2), y + rh), th.text, f.normal, Align::Left);
            if !k.detail.is_empty() {
                let color = if k.kind == Kind::Search { th.dim } else { th.accent };
                g.text(&format!("–  {}", k.detail), rect(x + tw + s(8), y, q.right - s(10), y + rh), color, f.normal, Align::Left);
            }
        }
    }
}
