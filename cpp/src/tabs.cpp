// Tabs and their pages: opening, switching, shortcuts, and the memory manager.
#include "app.h"

#include <commdlg.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <algorithm>

// The engine crashes if a view is closed while one of its own events is being handled (Ctrl+W typed in a page is one), so
// views always close from the message loop.
static void CloseLater(Tab* t) {
  if (t->ctrl) {
    ComPtr<ICoreWebView2Controller> c = t->ctrl;
    c->put_IsVisible(FALSE);
    if (t->win && LastPage(t)) {  // the engine goes with it, and the session's cookies with the engine
      ComPtr<ICoreWebView2> web = t->web;
      std::wstring pid = t->win->profile->id;
      Post([c, web, pid] {
        auto close = [c] { Post([c] { c->Close(); }); };
        if (Profile* p = FindProfile(pid)) KeepCookies(p, web.Get(), close); else close();
      });
    } else {
      Post([c] { c->Close(); });
    }
  }
  t->ctrl.Reset();
  t->web.Reset();
}

Tab::~Tab() {
  if (ctrl) ctrl->Close();
  if (icon) DeleteObject(icon);
}

Tab* TabById(int id) {
  for (auto& w : g.windows) for (auto& t : w->tabs) if (t->id == id) return t.get();
  return nullptr;
}

static bool Fronts(const Tab* t) { return t->win && t->win->active == t; }

// ---------------------------------------------------------------- creating a page

static void AfterNavigation(Tab* t, bool ok);
static void OpenPending(Tab* t);
static void SwitchView(Tab* t, const std::wstring& url);
static void Wire(Tab* t);
static void OnNewWindow(Tab* from, ICoreWebView2NewWindowRequestedEventArgs* a);

static void CreateView(Tab* t, ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args, ComPtr<ICoreWebView2Deferral> deferral) {
  t->state = TabState::Loading;
  t->own = !args && IsOwnPage(t->url);
  const int id = t->id;
  auto finish = [args, deferral](ICoreWebView2* web) {
    if (!args) return;
    if (web) args->put_NewWindow(web);
    args->put_Handled(TRUE);
    if (deferral) deferral->Complete();
  };
  WithEngine([id, finish, args] {
    Tab* t = TabById(id);
    if (!t || !g.env) { finish(nullptr); return; }
    ComPtr<ICoreWebView2Environment10> env10;
    ComPtr<ICoreWebView2ControllerOptions> opt;
    if (SUCCEEDED(g.env.As(&env10)) && SUCCEEDED(env10->CreateCoreWebView2ControllerOptions(&opt))) {
      // The browser's own pages get an engine profile to themselves. No extension is ever installed
      // there, so none can read them or press their buttons.
      opt->put_ProfileName(t->own ? L"FeatherPages" : t->win->profile->id.c_str());
      opt->put_IsInPrivateModeEnabled(t->win->incognito && !t->own);
    }
    auto done = Cb<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [id, finish, args](HRESULT hr, ICoreWebView2Controller* c) {
          Tab* t = TabById(id);
          if (!t || FAILED(hr) || !c) {
            if (c) c->Close();
            finish(nullptr);
            if (t) {
              Log(L"web view failed: 0x%08lx", (unsigned long)hr);
              t->state = TabState::Freed;
              t->crashed = true;
              t->loading = false;
              t->win->Redraw(true);
            }
            return;
          }
          t->ctrl = c;
          c->get_CoreWebView2(&t->web);
          t->state = TabState::Live;
          Wire(t);
          WireFind(t);
          finish(t->web.Get());
          // A new view starts on an empty page. Going somewhere before that page is up makes the engine forget the
          // first address once a second one opens, and "back" would miss it. So ask the empty page for an answer first.
          if (!args && FAILED(t->web->ExecuteScript(L"1", Cb<ICoreWebView2ExecuteScriptCompletedHandler>([id](HRESULT, LPCWSTR) {
                Tab* t = TabById(id);
                if (t && t->web) RestoreCookies(t, [id] { Tab* t = TabById(id); if (t && t->web) WhenAdsReady(t, [id] { Tab* t = TabById(id); if (t && t->web) OpenPending(t); }); });
              }).Get()))) OpenPending(t);
          if (!t->win->incognito && !t->own) SyncProfile(t->win->profile);
          t->win->Layout();
          const bool front = Fronts(t);
          c->put_IsVisible(front && !IsIconic(t->win->hwnd));
          if (!front && !t->hiddenSince) t->hiddenSince = GetTickCount64();
          if (front && !t->win->editing && GetForegroundWindow() == t->win->hwnd) c->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        });
    // The page's own window is made a child of the browser window; it is resized in Layout().
    HRESULT hr = opt ? env10->CreateCoreWebView2ControllerWithOptions(t->win->hwnd, opt.Get(), done.Get())
                     : g.env->CreateCoreWebView2Controller(t->win->hwnd, done.Get());
    if (FAILED(hr)) { finish(nullptr); t->state = TabState::Freed; t->crashed = true; t->win->Redraw(true); }
  });
}

static void OpenPending(Tab* t) {
  // Called once a fresh view is ready to show t->url.
  if (!t->web || t->url.empty()) return;
  if (t->own != IsOwnPage(t->url)) { SwitchView(t, std::wstring(t->url)); return; }  // changed while the view was being made
  t->ownNavigation = true;
  if (FAILED(t->web->Navigate(ToEngine(t->url).c_str()))) {
    // Not an address after all.
    t->web->Navigate(Replace(g.set.search, L"%s", UrlEncode(t->url)).c_str());
  }
}

// ---------------------------------------------------------------- events

static void SaveBackList(Tab* t, std::function<void()> then) {
  const int id = t->id;
  if (!t->web) { then(); return; }
  HRESULT hr = t->web->CallDevToolsProtocolMethod(
      L"Page.getNavigationHistory", L"{}",
      Cb<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([id, then](HRESULT hr, LPCWSTR json) {
        Tab* t = TabById(id);
        Json j;
        if (t && SUCCEEDED(hr) && json && Json::Parse(json, j)) {
          int cur = j[L"currentIndex"].Int(-1), n = (int)j[L"entries"].a.size();
          std::vector<NavEntry> b, f;
          for (int i = 0; i < n; ++i) {
            const Json& e = j[L"entries"].a[i];
            NavEntry x{FromEngine(e[L"url"].Str()), e[L"title"].Str()};
            if (x.url.empty() || x.url == L"about:blank") continue;
            if (i < cur) b.push_back(x);
            else if (i > cur) f.push_back(x);
          }
          // What was saved from an earlier life of this tab lies further back.
          std::vector<NavEntry> all = t->back;
          all.insert(all.end(), b.begin(), b.end());
          if (all.size() > 50) all.erase(all.begin(), all.end() - 50);
          t->back = std::move(all);
          if (!f.empty()) t->forward = std::move(f);
        }
        then();
      }).Get());
  if (FAILED(hr)) then();
}

static void Wire(Tab* t) {
  const int id = t->id;
  ICoreWebView2* w = t->web.Get();
  EventRegistrationToken k;

  ComPtr<ICoreWebView2Settings> s;
  if (SUCCEEDED(w->get_Settings(&s)) && s) {
    s->put_IsStatusBarEnabled(TRUE);
    s->put_AreDefaultContextMenusEnabled(TRUE);
    s->put_IsZoomControlEnabled(TRUE);
    s->put_AreHostObjectsAllowed(FALSE);
    ComPtr<ICoreWebView2Settings4> s4;
    if (SUCCEEDED(s.As(&s4))) { s4->put_IsPasswordAutosaveEnabled(g.set.passwords && !t->win->incognito); s4->put_IsGeneralAutofillEnabled(TRUE); }
    ComPtr<ICoreWebView2Settings6> s6;
    if (SUCCEEDED(s.As(&s6))) s6->put_IsSwipeNavigationEnabled(TRUE);
  }
  ComPtr<ICoreWebView2Controller2> c2;
  if (SUCCEEDED(t->ctrl.As(&c2))) {
    COREWEBVIEW2_COLOR c = {255, 255, 255, 255};
    if (IsOwnPage(t->url) || t->win->th.dark) { COLORREF p = IsOwnPage(t->url) ? t->win->th.page : RGB(32, 33, 36); c = {255, GetRValue(p), GetGValue(p), GetBValue(p)}; }
    c2->put_DefaultBackgroundColor(c);
  }
  t->zoom = 1;
  ApplyZoom(t);

  t->ctrl->add_AcceleratorKeyPressed(Cb<ICoreWebView2AcceleratorKeyPressedEventHandler>(
      [id](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) {
        Tab* t = TabById(id);
        COREWEBVIEW2_KEY_EVENT_KIND kind;
        UINT vk = 0;
        a->get_KeyEventKind(&kind);
        a->get_VirtualKey(&vk);
        if (!t || (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)) return;
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        // AltGr types characters on many keyboards; it isn't Ctrl+Alt.
        if (ctrl && alt && GetKeyState(VK_RMENU) < 0) return;
        if (!HandleKey(t->win, vk, ctrl, shift, alt, true)) return;
        a->put_Handled(TRUE);
      }).Get(), &k);

  t->ctrl->add_MoveFocusRequested(Cb<ICoreWebView2MoveFocusRequestedEventHandler>(
      [id](ICoreWebView2Controller*, ICoreWebView2MoveFocusRequestedEventArgs* a) {
        if (Tab* t = TabById(id)) { t->win->FocusOmni(); a->put_Handled(TRUE); }
      }).Get(), &k);

  t->ctrl->add_GotFocus(Cb<ICoreWebView2FocusChangedEventHandler>([id](ICoreWebView2Controller*, IUnknown*) {
        Tab* t = TabById(id);
        if (t) { t->win->HideList(); if (ExtensionPopupOpen()) HideExtension(); }
      }).Get(), &k);

  w->add_NavigationStarting(Cb<ICoreWebView2NavigationStartingEventHandler>(
      [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
        Tab* t = TabById(id);
        if (!t) return;
        LPWSTR u = nullptr;
        a->get_Uri(&u);
        std::wstring url = FromEngine(Take(u));
        // A website can't open the browser's own pages, and those hand websites over to an ordinary view.
        if (t->own != IsOwnPage(url)) {
          a->put_Cancel(TRUE);
          if (t->own && Starts(url, L"http")) Post([id, url] { if (Tab* t = TabById(id)) Go(t, url); });
          return;
        }
        a->get_NavigationId(&t->navigation);
        t->going = url;
        BOOL redirected = FALSE;
        a->get_IsRedirected(&redirected);
        if (!redirected && !t->stackNavigation && !t->ownNavigation) t->forward.clear();
        if (Fronts(t)) t->win->CloseFind();
        t->loading = true;
        t->crashed = false;
        t->checked = false;
        t->usesCamera = false;
        t->win->Redraw();
      }).Get(), &k);

  w->add_SourceChanged(Cb<ICoreWebView2SourceChangedEventHandler>([id](ICoreWebView2* w, ICoreWebView2SourceChangedEventArgs*) {
        Tab* t = TabById(id);
        if (!t) return;
        LPWSTR u = nullptr;
        w->get_Source(&u);
        std::wstring url = FromEngine(Take(u));
        if (url.empty() || url == L"about:blank") { if (!t->url.empty() && t->ownNavigation) return; }
        bool host = UrlHost(url) != UrlHost(t->url);
        t->url = url;
        if (host) ApplyZoom(t);
        if (host && t->icon) { DeleteObject(t->icon); t->icon = nullptr; }
        if (Fronts(t)) { if (!t->omniTyped) t->win->ShowUrl(); t->win->Layout(); t->win->Redraw(); }  // the buttons in the address bar depend on the address
        g.sessionDirty = true;
      }).Get(), &k);

  w->add_DocumentTitleChanged(Cb<ICoreWebView2DocumentTitleChangedEventHandler>([id](ICoreWebView2* w, IUnknown*) {
        Tab* t = TabById(id);
        if (!t) return;
        LPWSTR s = nullptr;
        w->get_DocumentTitle(&s);
        t->title = Take(s);
        if (!t->win->incognito) t->win->profile->history.SetTitle(t->url, t->title);
        if (Fronts(t)) SetWindowTextW(t->win->hwnd, (t->title.empty() ? std::wstring(APP_NAME) : t->title + L" - " APP_NAME).c_str());
        t->win->Redraw();
        g.sessionDirty = true;
      }).Get(), &k);

  w->add_HistoryChanged(Cb<ICoreWebView2HistoryChangedEventHandler>([id](ICoreWebView2*, IUnknown*) {
        if (Tab* t = TabById(id)) t->win->Redraw();
      }).Get(), &k);

  w->add_NavigationCompleted(Cb<ICoreWebView2NavigationCompletedEventHandler>(
      [id](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) {
        Tab* t = TabById(id);
        if (!t) return;
        BOOL ok = FALSE;
        UINT64 n = 0;
        a->get_IsSuccess(&ok);
        a->get_NavigationId(&n);
        // Not one that a newer one replaced, nor the empty page a new view starts on.
        if (n != t->navigation) return;
        COREWEBVIEW2_WEB_ERROR_STATUS why = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
        if (!ok) a->get_WebErrorStatus(&why);
        if (ok || !AskAgain(t, (int)why)) AfterNavigation(t, ok);
      }).Get(), &k);

  w->add_NewWindowRequested(Cb<ICoreWebView2NewWindowRequestedEventHandler>(
      [id](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) {
        Tab* t = TabById(id);
        if (t) OnNewWindow(t, a);
        else a->put_Handled(TRUE);
      }).Get(), &k);

  w->add_WindowCloseRequested(Cb<ICoreWebView2WindowCloseRequestedEventHandler>([id](ICoreWebView2*, IUnknown*) {
        Post([id] { if (Tab* t = TabById(id)) CloseTab(t); });
      }).Get(), &k);

  w->add_ContainsFullScreenElementChanged(Cb<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
      [id](ICoreWebView2* w, IUnknown*) {
        Tab* t = TabById(id);
        if (!t) return;
        BOOL f = FALSE;
        w->get_ContainsFullScreenElement(&f);
        t->fullscreen = f;
        if (Fronts(t)) t->win->SetFull(f);
      }).Get(), &k);

  w->add_ProcessFailed(Cb<ICoreWebView2ProcessFailedEventHandler>([id](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) {
        COREWEBVIEW2_PROCESS_FAILED_KIND kind;
        a->get_ProcessFailedKind(&kind);
        Log(L"process failed, kind %d", (int)kind);
        if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
          // The whole engine went (a crash, or Windows updating it): start it again.
          Post([] {
            if (!g.env || g.quitting) return;
            g.env.Reset();
            for (auto& p : g.profiles) p->synced = false;
            HideExtension();
            for (auto& w : g.windows) {
              for (auto& t : w->tabs) {
                if (t->state == TabState::Empty) continue;
                t->web.Reset();
                t->ctrl.Reset();
                t->state = TabState::Freed;
                t->loading = t->audible = false;
              }
              if (w->active && w->active->state == TabState::Freed) Activate(w.get(), w->active);
              w->Redraw(true);
            }
          });
        } else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) {
          Post([id] {
            Tab* t = TabById(id);
            if (!t) return;
            t->crashed = true;
            t->loading = false;
            t->web.Reset();
            CloseLater(t);
            t->state = TabState::Freed;
            t->win->Redraw(true);
          });
        }
      }).Get(), &k);

  w->add_PermissionRequested(Cb<ICoreWebView2PermissionRequestedEventHandler>([id](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) {
        COREWEBVIEW2_PERMISSION_KIND kind;
        a->get_PermissionKind(&kind);
        Tab* t = TabById(id);
        // The engine asks the person itself. We only remember not to put a call to sleep.
        if (t && (kind == COREWEBVIEW2_PERMISSION_KIND_CAMERA || kind == COREWEBVIEW2_PERMISSION_KIND_MICROPHONE)) t->usesCamera = true;
      }).Get(), &k);

  // The browser's own pages. They're answered from inside the app; nothing goes to the network.
  if (t->own) {
  w->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
  w->add_WebResourceRequested(Cb<ICoreWebView2WebResourceRequestedEventHandler>(
      [id](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) {
        ComPtr<ICoreWebView2WebResourceRequest> rq;
        a->get_Request(&rq);
        LPWSTR u = nullptr;
        if (rq) rq->get_Uri(&u);
        std::wstring type;
        Tab* t = TabById(id);
        std::string body = PageFor(t ? t->win->profile : nullptr, FromEngine(Take(u)), type);
        ComPtr<IStream> st;
        st.Attach(SHCreateMemStream((const BYTE*)body.data(), (UINT)body.size()));
        ComPtr<ICoreWebView2WebResourceResponse> rs;
        g.env->CreateWebResourceResponse(st.Get(), body.empty() ? 404 : 200, body.empty() ? L"Not Found" : L"OK",
            (L"Content-Type: " + type + L"\r\nCache-Control: " + (type == L"image/png" ? L"max-age=600" : L"no-store") + L"\r\n"
             L"Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src 'self' data:; frame-ancestors 'none'").c_str(), &rs);
        a->put_Response(rs.Get());
      }).Get(), &k);
  w->add_WebMessageReceived(Cb<ICoreWebView2WebMessageReceivedEventHandler>(
      [id](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
        LPWSTR src = nullptr, js = nullptr;
        a->get_Source(&src);
        if (!IsOwnPage(FromEngine(Take(src)))) return;  // only our own pages may give the browser orders
        a->get_WebMessageAsJson(&js);
        Json m;
        std::wstring text = Take(js);
        if (!Json::Parse(text, m)) return;
        Post([id, m] { if (Tab* t = TabById(id)) if (t->own) PageMessage(t, m); });
      }).Get(), &k);
  }

  ComPtr<ICoreWebView2_8> w8;
  if (SUCCEEDED(t->web.As(&w8))) {
    w8->put_IsMuted(t->muted);
    w8->add_IsDocumentPlayingAudioChanged(Cb<ICoreWebView2IsDocumentPlayingAudioChangedEventHandler>([id](ICoreWebView2* w, IUnknown*) {
          Tab* t = TabById(id);
          ComPtr<ICoreWebView2_8> w8;
          BOOL on = FALSE;
          if (!t || FAILED(w->QueryInterface(IID_PPV_ARGS(&w8)))) return;
          w8->get_IsDocumentPlayingAudio(&on);
          t->audible = on;
          if (!on && t->hiddenSince) t->hiddenSince = GetTickCount64();  // its rest starts when the sound stops
          t->win->Redraw();
        }).Get(), &k);
  }
  ComPtr<ICoreWebView2_15> w15;
  if (SUCCEEDED(t->web.As(&w15)))
    w15->add_FaviconChanged(Cb<ICoreWebView2FaviconChangedEventHandler>([id](ICoreWebView2* w, IUnknown*) {
          ComPtr<ICoreWebView2_15> w15;
          if (FAILED(w->QueryInterface(IID_PPV_ARGS(&w15)))) return;
          w15->GetFavicon(COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG, Cb<ICoreWebView2GetFaviconCompletedHandler>([id](HRESULT hr, IStream* s) {
                Tab* t = TabById(id);
                if (!t || FAILED(hr) || !s) return;
                std::string png;
                char b[4096];
                ULONG n = 0;
                LARGE_INTEGER z = {};
                s->Seek(z, STREAM_SEEK_SET, nullptr);
                while (SUCCEEDED(s->Read(b, sizeof b, &n)) && n && png.size() < 1000000) png.append(b, n);
                SetIcon(t, png);
              }).Get());
        }).Get(), &k);
  ComPtr<ICoreWebView2_9> w9;
  if (SUCCEEDED(t->web.As(&w9))) w9->put_DefaultDownloadDialogCornerAlignment(COREWEBVIEW2_DEFAULT_DOWNLOAD_DIALOG_CORNER_ALIGNMENT_TOP_RIGHT);

  // Right-click menu: Chrome's choices for links and selected text, on top of the engine's own.
  ComPtr<ICoreWebView2_11> w11;
  if (SUCCEEDED(t->web.As(&w11)))
    w11->add_ContextMenuRequested(Cb<ICoreWebView2ContextMenuRequestedEventHandler>([id](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) {
          Tab* t = TabById(id);
          ComPtr<ICoreWebView2ContextMenuTarget> tg;
          ComPtr<ICoreWebView2ContextMenuItemCollection> items;
          ComPtr<ICoreWebView2Environment9> e9;
          if (!t || !g.env || FAILED(g.env.As(&e9)) || FAILED(a->get_ContextMenuTarget(&tg)) || FAILED(a->get_MenuItems(&items))) return;
          UINT32 n = 0;
          items->get_Count(&n);
          for (UINT32 i = n; i-- > 0;) {  // replaced by the three below
            ComPtr<ICoreWebView2ContextMenuItem> it;
            LPWSTR nm = nullptr;
            if (FAILED(items->GetValueAtIndex(i, &it))) continue;
            it->get_Name(&nm);
            std::wstring name = Take(nm);
            if (name == L"openLinkInNewWindow" || name == L"webSearch") items->RemoveValueAtIndex(i);
          }
          UINT32 at = 0;
          auto add = [&](const std::wstring& label, std::function<void()> f) {
            ComPtr<ICoreWebView2ContextMenuItem> it;
            if (FAILED(e9->CreateContextMenuItem(label.c_str(), nullptr, COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND, &it))) return;
            EventRegistrationToken k;
            it->add_CustomItemSelected(Cb<ICoreWebView2CustomItemSelectedEventHandler>([f](ICoreWebView2ContextMenuItem*, IUnknown*) { Post(f); }).Get(), &k);
            items->InsertValueAtIndex(at++, it.Get());
          };
          BOOL has = FALSE;
          tg->get_HasLinkUri(&has);
          if (has) {
            LPWSTR u = nullptr;
            tg->get_LinkUri(&u);
            std::wstring url = Take(u), sch = UrlScheme(url);
            if (sch != L"javascript" && sch != L"feather") {
              add(L"Open link in new tab", [id, url] { if (Tab* t = TabById(id)) NewTab(t->win, url, false, -1, t); });
              add(L"Open link in new window", [id, url] { if (Tab* t = TabById(id)) { Window* w = NewWindow(t->win->profile, t->win->incognito); NewTab(w, url, true); } });
              if (!t->win->incognito) add(L"Open link in incognito window", [id, url] { if (Tab* t = TabById(id)) { Window* w = NewWindow(t->win->profile, true); NewTab(w, url, true); } });
            }
          }
          tg->get_HasSelection(&has);
          if (has) {
            LPWSTR s = nullptr;
            tg->get_SelectionText(&s);
            std::wstring sel = Trim(Take(s));
            if (!sel.empty()) {
              std::wstring shown = sel.size() > 30 ? sel.substr(0, 30) + L"\x2026" : sel;
              for (auto& c : shown) if (c == L'\n' || c == L'\r' || c == L'\t') c = L' ';
              add(L"Search " + g.set.searchName + L" for \x201C" + Replace(shown, L"&", L"&&") + L"\x201D",
                  [id, sel] { if (Tab* t = TabById(id)) NewTab(t->win, Replace(g.set.search, L"%s", UrlEncode(sel)), true, -1, t); });
            }
          }
        }).Get(), &k);
}

static void AfterNavigation(Tab* t, bool ok) {
  LPWSTR u = nullptr;
  if (t->web && SUCCEEDED(t->web->get_Source(&u))) {
    std::wstring s = FromEngine(Take(u));
    if (!s.empty() && s != L"about:blank") t->url = s;
  }
  t->loading = false;
  std::wstring sch = UrlScheme(t->url);
  if (ok && !t->win->incognito && (sch == L"http" || sch == L"https" || sch == L"file"))
    t->win->profile->history.Add(t->url, t->title, Now(), t->stackNavigation ? 0 : 1, t->typedNext);
  if (ok && t->scrollY > 0 && t->stackNavigation == false && t->ownNavigation && t->web)
    t->web->ExecuteScript(Fmt(L"scrollTo(0,%d)", t->scrollY).c_str(), nullptr);
  t->scrollY = 0;
  t->typedNext = 0;
  t->ownNavigation = t->stackNavigation = false;
  t->win->Redraw();
  g.sessionDirty = true;
}

static void OnNewWindow(Tab* from, ICoreWebView2NewWindowRequestedEventArgs* a) {
  LPWSTR u = nullptr;
  a->get_Uri(&u);
  std::wstring url = Take(u);
  BOOL user = FALSE;
  a->get_IsUserInitiated(&user);
  a->put_Handled(TRUE);
  if (!user) return;  // the pop-up blocker
  if (IsOwnPage(FromEngine(url)) || from->own) return;
  const bool middle = (GetAsyncKeyState(VK_MBUTTON) & 0x8001) != 0;
  const bool ctrl = GetKeyState(VK_CONTROL) < 0 || (GetAsyncKeyState(VK_CONTROL) & 0x8000);
  const bool shift = GetKeyState(VK_SHIFT) < 0 || (GetAsyncKeyState(VK_SHIFT) & 0x8000);
  ComPtr<ICoreWebView2WindowFeatures> wf;
  BOOL sized = FALSE;
  a->get_WindowFeatures(&wf);
  if (wf) wf->get_HasSize(&sized);
  const bool click = ctrl || shift || middle;
  if (sized && !click) {  // a small window of its own, such as "Sign in with ..."
    UINT32 cw = 500, ch = 600, x = 0, y = 0;
    BOOL pos = FALSE;
    wf->get_Width(&cw);
    wf->get_Height(&ch);
    wf->get_HasPosition(&pos);
    RECT r;
    GetWindowRect(from->win->hwnd, &r);
    int W = std::min<int>(from->win->S(std::max<UINT32>(cw, 200)), 3000), H = std::min<int>(from->win->S(std::max<UINT32>(ch, 150)) + from->win->S(80), 2000);
    int X = r.left + (r.right - r.left - W) / 2, Y = std::max<int>(r.top, r.top + (r.bottom - r.top - H) / 2);
    if (pos) { wf->get_Left(&x); wf->get_Top(&y); (void)x; (void)y; }
    RECT pr = {X, Y, X + W, Y + H};
    auto w = std::make_unique<Window>();
    Window* nw = w.get();
    nw->profile = from->win->profile;
    nw->incognito = from->win->incognito;
    nw->popup = true;
    g.windows.push_back(std::move(w));
    nw->Create(&pr, true);
    NewTab(nw, url, true, -1, from, a);
    return;
  }
  if (shift && !ctrl && !middle) {
    Window* w = NewWindow(from->win->profile, from->win->incognito);
    NewTab(w, url, true, -1, from, a);
    return;
  }
  Window* host = from->win;
  if (host->popup) {  // links in a small window open in a normal one
    host = nullptr;
    for (auto& w : g.windows) if (!w->popup && w->incognito == from->win->incognito && w->profile == from->win->profile) host = w.get();
    if (!host) host = NewWindow(from->win->profile, from->win->incognito);
  }
  bool front = !(ctrl || middle) || shift;
  NewTab(host, url, front, -1, from, a);
}

// ---------------------------------------------------------------- tab operations

Tab* NewTab(Window* w, const std::wstring& url, bool front, int at, Tab* opener, ICoreWebView2NewWindowRequestedEventArgs* args) {
  auto o = std::make_unique<Tab>();
  Tab* t = o.get();
  t->id = g.nextTab++;
  t->win = w;
  t->url = url == L"feather://newtab" ? L"" : url;
  if (at < 0) {
    at = (int)w->tabs.size();
    // Like Chrome: a tab opened from a page goes next to it, after its other children.
    if (opener && opener->win == w) {
      at = w->Index(opener) + 1;
      while (at < (int)w->tabs.size() && w->tabs[at]->opener == opener->id) ++at;
    }
  }
  int pins = 0;
  for (auto& x : w->tabs) pins += x->pinned;
  at = std::max(at, pins);
  t->opener = opener ? opener->id : 0;
  w->tabs.insert(w->tabs.begin() + std::min<int>(at, (int)w->tabs.size()), std::move(o));
  if (args) {
    ComPtr<ICoreWebView2Deferral> d;
    args->GetDeferral(&d);
    t->loading = true;
    CreateView(t, args, d);
  } else if (!t->url.empty()) {
    if (HBITMAP b = w->profile->IconFor(t->url)) t->icon = (HBITMAP)CopyImage(b, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
    if (front) t->state = TabState::Freed;  // Activate opens it
    else { t->loading = true; CreateView(t, nullptr, nullptr); }
  }
  if (front || !w->active) Activate(w, t);
  else { t->hiddenSince = GetTickCount64(); w->Layout(); w->Redraw(); }
  g.sessionDirty = true;
  return t;
}

static void Hide(Tab* t) {
  t->hiddenSince = GetTickCount64();
  if (!t->ctrl) return;
  t->ctrl->put_IsVisible(FALSE);
  ComPtr<ICoreWebView2_19> w19;
  if (SUCCEEDED(t->web.As(&w19))) w19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
}

static void Show(Tab* t) {
  if (!t->ctrl) return;
  ComPtr<ICoreWebView2_19> w19;
  if (SUCCEEDED(t->web.As(&w19))) w19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
  t->ctrl->put_IsVisible(TRUE);  // also wakes a frozen page
  if (t->state == TabState::Asleep) t->state = TabState::Live;
}

void Activate(Window* w, Tab* t) {
  if (!t) return;
  Tab* old = w->active;
  if (old && old != t) {
    w->CloseFind();
    // Keep what was being typed in the address bar with its tab.
    old->omniTyped = w->editing;
    if (w->editing) old->omniText = w->EditText();
    w->editing = false;
    w->typed.clear();
    Hide(old);
  }
  w->active = t;
  t->hiddenSince = 0;
  t->checked = false;
  w->recentTabs.erase(std::remove(w->recentTabs.begin(), w->recentTabs.end(), t->id), w->recentTabs.end());
  w->recentTabs.insert(w->recentTabs.begin(), t->id);
  w->HideList();
  HideExtension();
  if (t->state == TabState::Freed && !t->crashed && !t->url.empty()) {
    t->loading = true;
    CreateView(t, nullptr, nullptr);
  } else if (!IsIconic(w->hwnd)) Show(t);
  if (w->full != t->fullscreen && (w->full || t->fullscreen)) w->SetFull(t->fullscreen);
  w->ShowUrl(true);
  w->Layout();
  w->Redraw(true);
  SetWindowTextW(w->hwnd, (t->title.empty() ? (t->url.empty() ? std::wstring(L"New tab - " APP_NAME) : std::wstring(APP_NAME)) : t->title + L" - " APP_NAME).c_str());
  if (t->state == TabState::Empty) w->FocusOmni();
  else if (t->ctrl && GetForegroundWindow() == w->hwnd) t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  else if (GetFocus() == w->edit) SetFocus(w->hwnd);
  g.sessionDirty = true;
}

void CloseTab(Tab* t, bool remember) {
  Window* w = t->win;
  int i = w->Index(t);
  if (i < 0) return;
  if (remember && !w->incognito && !w->popup && !t->url.empty()) {
    ClosedTab c;
    c.url = t->url;
    c.title = t->title;
    c.back = t->back;
    c.profile = w->profile->id;
    g.closed.push_back(std::move(c));
    if (g.closed.size() > 25) g.closed.erase(g.closed.begin());
  }
  if (w->tabs.size() == 1) { CloseWindowNow(w); return; }
  Tab* next = nullptr;
  if (w->active == t) {
    // Back to the page that opened it, else the tab that takes its place.
    if (t->opener) for (auto& x : w->tabs) if (x->id == t->opener) next = x.get();
    if (i + 1 < (int)w->tabs.size() && (!next || w->tabs[i + 1]->opener == t->opener)) next = w->tabs[i + 1].get();
    if (!next) next = w->tabs[i ? i - 1 : 1].get();
    w->active = nullptr;
  }
  std::unique_ptr<Tab> gone = std::move(w->tabs[i]);
  w->tabs.erase(w->tabs.begin() + i);
  w->recentTabs.erase(std::remove(w->recentTabs.begin(), w->recentTabs.end(), t->id), w->recentTabs.end());
  if (next) Activate(w, next);
  else { w->Layout(); w->Redraw(); }
  g.sessionDirty = true;
  // The page itself is closed after the screen has been updated, so closing feels instant.
  Tab* raw = gone.release();
  Post([raw] { delete raw; });
}

void MoveTab(Window* w, int from, int to) {
  int n = (int)w->tabs.size();
  if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
  if (w->tabs[from]->pinned != w->tabs[to]->pinned) return;
  auto t = std::move(w->tabs[from]);
  w->tabs.erase(w->tabs.begin() + from);
  w->tabs.insert(w->tabs.begin() + to, std::move(t));
  w->Redraw();
  g.sessionDirty = true;
}

void MoveToWindow(Tab* t, Window* to, int at) {
  Window* from = t->win;
  int i = from->Index(t);
  if (i < 0 || from == to || from->incognito != to->incognito || from->profile != to->profile) return;
  Tab* next = nullptr;
  if (from->active == t && from->tabs.size() > 1) next = from->tabs[i + 1 < (int)from->tabs.size() ? i + 1 : i - 1].get();
  auto o = std::move(from->tabs[i]);
  from->tabs.erase(from->tabs.begin() + i);
  from->recentTabs.erase(std::remove(from->recentTabs.begin(), from->recentTabs.end(), t->id), from->recentTabs.end());
  if (from->active == t) from->active = nullptr;
  o->win = to;
  o->opener = 0;
  if (o->ctrl) o->ctrl->put_ParentWindow(to->hwnd);
  at = at < 0 ? (int)to->tabs.size() : std::min<int>(at, (int)to->tabs.size());
  to->tabs.insert(to->tabs.begin() + at, std::move(o));
  Activate(to, t);
  if (from->tabs.empty()) CloseWindowNow(from);
  else if (next) Activate(from, next);
  else from->Redraw();
}

// Our own pages and websites live in different engine profiles, so going between them needs a new view.
static void SwitchView(Tab* t, const std::wstring& url) {
  CloseLater(t);
  t->url = url;
  t->title.clear();
  t->audible = t->crashed = false;
  t->loading = true;
  if (t->icon) { DeleteObject(t->icon); t->icon = nullptr; }
  CreateView(t, nullptr, nullptr);
  t->win->ShowUrl(true);
  t->win->Layout();
  t->win->Redraw(true);
}

void Go(Tab* t, const std::wstring& url, bool typed) {
  if (url.empty()) return;
  t->win->CloseOffer();  // the person has moved on
  if (url == L"feather://downloads") { ShowDownloads(t->win); return; }
  if (url == L"feather://newtab") {
    if (t->state != TabState::Empty) {
      Window* w = t->win;
      CloseLater(t);
      t->state = TabState::Empty;
      t->url.clear();
      t->title.clear();
      t->loading = t->audible = false;
      if (t->icon) { DeleteObject(t->icon); t->icon = nullptr; }
      Activate(w, t);
    }
    return;
  }
  t->typedNext = typed ? 1 : 0;
  t->crashed = false;
  t->omniTyped = false;
  if (!t->web) {
    bool creating = t->state == TabState::Loading;
    t->url = url;
    t->title.clear();
    t->loading = true;
    if (!creating) CreateView(t, nullptr, nullptr);
    t->win->ShowUrl(true);
    t->win->Layout();
    t->win->Redraw(true);
    return;
  }
  if (t->own != IsOwnPage(url)) {
    if (!t->url.empty()) t->back.push_back({t->url, t->title});
    t->forward.clear();
    SwitchView(t, url);
    return;
  }
  t->ownNavigation = true;
  t->scrollY = 0;
  if (FAILED(t->web->Navigate(ToEngine(url).c_str()))) {
    t->ownNavigation = false;
    if (typed) t->web->Navigate(Replace(g.set.search, L"%s", UrlEncode(url)).c_str());
  }
  t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

static void StackGo(Tab* t, std::vector<NavEntry>& from, std::vector<NavEntry>& to) {
  if (from.empty()) return;
  NavEntry e = from.back();
  from.pop_back();
  to.push_back({t->url, t->title});
  t->ownNavigation = t->stackNavigation = true;
  if (t->web && t->own != IsOwnPage(e.url)) SwitchView(t, e.url);
  else if (t->web) t->web->Navigate(ToEngine(e.url).c_str());
  else { t->url = e.url; Activate(t->win, t); }
}
void GoBack(Tab* t) {
  BOOL can = FALSE;
  if (t->web) t->web->get_CanGoBack(&can);
  if (can) { t->stackNavigation = true; t->web->GoBack(); }
  else StackGo(t, t->back, t->forward);
}
void GoForward(Tab* t) {
  BOOL can = FALSE;
  if (t->web) t->web->get_CanGoForward(&can);
  if (can) { t->stackNavigation = true; t->web->GoForward(); }
  else StackGo(t, t->forward, t->back);
}

void Reload(Tab* t, bool hard) {
  t->crashed = false;
  if (!t->web) { if (!t->url.empty() && t->state != TabState::Loading) { t->state = TabState::Freed; Activate(t->win, t); } return; }
  if (hard) t->web->CallDevToolsProtocolMethod(L"Page.reload", L"{\"ignoreCache\":true}", nullptr);
  else t->web->Reload();
}

void ReopenClosed(Window* w) {
  if (g.closed.empty()) { if (LastTabs()) ReopenLast(w); return; }
  ClosedTab c = std::move(g.closed.back());
  g.closed.pop_back();
  Profile* p = FindProfile(c.profile);
  if (!p) p = w->profile;
  if (c.window || w->incognito || w->popup || w->profile != p) w = NewWindow(p, false);
  Tab* t = NewTab(w, c.url, true);
  t->title = c.title;
  t->back = c.back;
  for (auto& e : c.rest) {
    Tab* x = NewTab(w, L"", false);
    x->url = e.url;
    x->title = e.title;
    x->state = TabState::Freed;
  }
  w->Redraw(true);
}

// ---------------------------------------------------------------- memory manager

// Notes what must survive if the page is closed: the scroll position, the back list, and
// whether something has been typed into it (such a tab is never closed by us).
static void Check(Tab* t, std::function<void(Tab*)> then) {
  const int id = t->id;
  if (!t->web) return;
  static const wchar_t js[] =
      L"(()=>{let d=0;try{for(const e of document.querySelectorAll('input,textarea,select')){"
      L"if(e.type==='password'&&e.value){d=1;break}"
      L"if(['hidden','submit','button','reset','image','search'].includes(e.type)||e.disabled||e.readOnly)continue;"
      L"if(e.type==='checkbox'||e.type==='radio'){if(e.checked!==e.defaultChecked){d=1;break}continue}"
      L"if(e.type==='file'){if(e.files.length){d=1;break}continue}"
      L"if(e.tagName==='SELECT')continue;"
      L"if(e.value!==e.defaultValue&&e.value.trim()){d=1;break}}"
      L"if(!d&&navigator.userActivation&&navigator.userActivation.hasBeenActive)"
      L"for(const e of document.querySelectorAll('[contenteditable]:not([contenteditable=false])'))"
      L"if(e.textContent.trim()&&e.contains(getSelection().anchorNode)){d=1;break}}catch(e){}"
      L"return [d,Math.round(scrollY)]})()";
  t->web->ExecuteScript(js, Cb<ICoreWebView2ExecuteScriptCompletedHandler>([id, then](HRESULT hr, LPCWSTR r) {
        Tab* t = TabById(id);
        Json j;
        if (!t || Fronts(t)) return;
        if (SUCCEEDED(hr) && r && Json::Parse(r, j) && j.a.size() == 2) { t->dirty = j.a[0].Int() != 0; t->scrollY = j.a[1].Int(); }
        t->checked = true;
        then(t);
      }).Get());
}

static bool Protected(const Tab* t) {
  if (Fronts(t) || t->audible || t->usesCamera || t->loading) return true;
  std::wstring h = UrlHost(t->url);
  for (auto& n : g.set.neverSleep) if (h == n || Ends(h, L"." + n)) return true;
  return false;
}

void SleepTab(Tab* t) {
  if (t->state != TabState::Live || Protected(t) || !t->web) return;
  Check(t, [](Tab* t) {
    if (t->state != TabState::Live || Protected(t)) return;
    ComPtr<ICoreWebView2_3> w3;
    if (FAILED(t->web.As(&w3))) return;
    const int id = t->id;
    w3->TrySuspend(Cb<ICoreWebView2TrySuspendCompletedHandler>([id](HRESULT hr, BOOL ok) {
          Tab* t = TabById(id);
          if (t && SUCCEEDED(hr) && ok && t->state == TabState::Live && !Fronts(t)) { t->state = TabState::Asleep; t->win->Redraw(); }
        }).Get());
  });
}

static void Close(Tab* t) {  // frees the page, keeps the tab
  if (!t->ctrl) return;
  CloseLater(t);
  t->state = TabState::Freed;
  t->loading = t->audible = false;
  t->win->Redraw();
}

void FreeTab(Tab* t, bool force) {
  if ((t->state != TabState::Live && t->state != TabState::Asleep) || !t->web) return;
  // An incognito window's cookies live only as long as its pages, so those are only put to sleep.
  if (t->win->incognito || t->win->popup) { SleepTab(t); return; }
  if (Fronts(t) || (!force && Protected(t))) return;
  auto finish = [force](Tab* t) {
    if (t->dirty && !force) return;
    const int id = t->id;
    SaveBackList(t, [id, force] {
      Tab* t = TabById(id);
      if (t && !Fronts(t) && (force || !Protected(t))) Close(t);
    });
  };
  if (t->checked) finish(t);
  else Check(t, finish);
}

static size_t PrivateBytes(DWORD pid) {
  struct Ex2 : PROCESS_MEMORY_COUNTERS_EX { SIZE_T PrivateWorkingSetSize; ULONG64 SharedCommitUsage; } m = {};
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return 0;
  size_t r = 0;
  m.cb = sizeof(Ex2);
  // The same number Task Manager shows (private working set); older Windows only has the commit size.
  if (K32GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&m, sizeof(Ex2)) && m.PrivateWorkingSetSize) r = m.PrivateWorkingSetSize;
  else {
    PROCESS_MEMORY_COUNTERS_EX e = {};
    if (K32GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&e, sizeof e)) r = std::min(std::max(e.PrivateUsage, e.PagefileUsage), e.WorkingSetSize);
  }
  CloseHandle(h);
  return r;
}

size_t MeasureMb() {
  size_t sum = PrivateBytes(GetCurrentProcessId());
  ComPtr<ICoreWebView2Environment8> e8;
  ComPtr<ICoreWebView2ProcessInfoCollection> c;
  if (g.env && SUCCEEDED(g.env.As(&e8)) && SUCCEEDED(e8->GetProcessInfos(&c)) && c) {
    UINT n = 0;
    c->get_Count(&n);
    for (UINT i = 0; i < n; ++i) {
      ComPtr<ICoreWebView2ProcessInfo> p;
      INT32 pid = 0;
      if (SUCCEEDED(c->GetValueAtIndex(i, &p)) && SUCCEEDED(p->get_ProcessId(&pid))) sum += PrivateBytes((DWORD)pid);
    }
  }
  return sum >> 20;
}

size_t ChromeMb(int* processes) {
  size_t sum = 0;
  int n = 0;
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W e = {};
  e.dwSize = sizeof e;
  if (s != INVALID_HANDLE_VALUE) {
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e))
      if (!lstrcmpiW(e.szExeFile, L"chrome.exe")) { sum += PrivateBytes(e.th32ProcessID); ++n; }
    CloseHandle(s);
  }
  if (processes) *processes = n;
  return sum >> 20;
}

static size_t Budget() {
  if (g.set.budgetMb) return g.set.budgetMb;
  MEMORYSTATUSEX m = {};
  m.dwLength = sizeof m;
  GlobalMemoryStatusEx(&m);
  size_t mb = (size_t)(m.ullTotalPhys >> 20) / 5;  // a fifth of the PC's memory, between 700 MB and 2 GB
  return std::min<size_t>(std::max<size_t>(mb, 700), 2048);
}

// Runs every few seconds while there is something to manage.
void MemoryTick() {
  const ULONGLONG now = GetTickCount64();
  std::vector<Tab*> idle;
  bool any = false;
  for (auto& w : g.windows) for (auto& t : w->tabs) {
    if (!t->web) continue;
    any = true;
    if (!t->hiddenSince) continue;
    ULONGLONG rest = (now - t->hiddenSince) / 1000;
    if (t->state == TabState::Live && rest >= (ULONGLONG)g.set.sleepAfter) SleepTab(t.get());
    if (g.set.discardAfter && rest >= (ULONGLONG)g.set.discardAfter * 60) FreeTab(t.get());
    else if (!w->incognito && rest > 10) idle.push_back(t.get());
  }
  if (!any) { if (g.memoryMb) g.memoryMb = MeasureMb(); return; }
  size_t mb = MeasureMb(), limit = Budget();
  if (mb != g.memoryMb) {
    g.memoryMb = mb;
    // Its width changes with the number, so the address box may have to move.
    if (g.set.showMemory) for (auto& w : g.windows) if (!w->popup && !IsIconic(w->hwnd)) { w->Layout(); w->Redraw(); }
  }
  MEMORYSTATUSEX m = {};
  m.dwLength = sizeof m;
  GlobalMemoryStatusEx(&m);
  if (mb > limit || m.dwMemoryLoad >= 92) {  // over the limit, or the PC itself is short of memory
    std::sort(idle.begin(), idle.end(), [](Tab* a, Tab* b) { return a->hiddenSince < b->hiddenSince; });
    int freed = 0;
    for (Tab* t : idle) if (!Protected(t) && !(t->checked && t->dirty)) { FreeTab(t); if (++freed == 2) break; }
  }
}

void ApplyWindowVisible(Window* w) {
  if (!w->active || !w->active->ctrl) return;
  if (IsIconic(w->hwnd)) { Hide(w->active); w->active->hiddenSince = 0; }
  else Show(w->active);
}

void SetIcon(Tab* t, const std::string& png) {
  HBITMAP b = png.empty() ? nullptr : PngToBitmap(png, 32);
  if (t->icon) DeleteObject(t->icon);
  t->icon = b;
  if (b && !t->win->incognito) t->win->profile->SaveIcon(t->url, png);
  t->win->Redraw();
}

// ---------------------------------------------------------------- keyboard shortcuts
//
// The same as Chrome on Windows. Returns false for keys that the page or the address bar should get.

// Finding goes through our own bar. False hands the key to the page, whose engine then opens its own.
static bool Find(Window* w, int dir, bool fromPage) {
  if (w->Find(dir)) return true;
  Tab* t = w->active;
  if (fromPage || !t || !t->ctrl) return false;
  t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  return true;
}

void ApplyZoom(Tab* t) {
  double z = t->win->profile->zooms[UrlHost(t->url).c_str()].Num(1);
  if (!t->ctrl || (z == t->zoom) || z < .25 || z > 5) return;
  t->zoom = z;
  t->ctrl->put_ZoomFactor(z);
}

static void Zoom(Tab* t, int dir) {
  static const double z[] = {.25, .33, .5, .67, .75, .8, .9, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 5};
  if (!t || !t->ctrl) return;
  double c = 1;
  t->ctrl->get_ZoomFactor(&c);
  double to = 1;
  if (dir > 0) { to = 5; for (double v : z) if (v > c + .01) { to = v; break; } }
  if (dir < 0) { to = .25; for (double v : z) if (v < c - .01) to = v; }
  t->zoom = to;
  t->ctrl->put_ZoomFactor(to);
  const std::wstring host = UrlHost(t->url);
  Profile* p = t->win->profile;
  if (t->win->incognito || host.empty()) return;
  if (to == 1) p->zooms.Erase(host); else p->zooms.Set(host, to);
  SaveJson(Join(p->dir, L"zoom.json"), p->zooms);
  for (auto& w : g.windows) if (w->profile == p && !w->incognito) for (auto& x : w->tabs) if (x.get() != t && UrlHost(x->url) == host) ApplyZoom(x.get());
}

void ShowDownloads(Window* w) {
  ComPtr<ICoreWebView2_9> w9;
  if (w->active && w->active->web && SUCCEEDED(w->active->web.As(&w9))) {
    BOOL open = FALSE;
    w9->get_IsDefaultDownloadDialogOpen(&open);
    if (open) w9->CloseDefaultDownloadDialog(); else w9->OpenDefaultDownloadDialog();
    return;
  }
  PWSTR p = nullptr;  // no page open to show the list over: open the folder
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) ShellExecuteW(w->hwnd, L"open", p, nullptr, nullptr, SW_SHOWNORMAL);
  CoTaskMemFree(p);
}

static void OpenFile(Window* w) {
  wchar_t f[4096] = {};
  OPENFILENAMEW o = {};
  o.lStructSize = sizeof o;
  o.hwndOwner = w->hwnd;
  o.lpstrFile = f;
  o.nMaxFile = 4096;
  o.lpstrFilter = L"Pages and documents\0*.htm;*.html;*.pdf;*.svg;*.txt;*.png;*.jpg;*.jpeg;*.gif;*.webp;*.mp4;*.webm;*.json;*.xml\0All files\0*.*\0";
  o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
  if (GetOpenFileNameW(&o) && w->active) Go(w->active, FixUrl(f), false);
}

static void BookmarkPage(Window* w) {
  Tab* t = w->active;
  if (!t || t->url.empty()) return;
  Bookmarks& b = w->profile->bookmarks;
  if (b.FindUrl(t->url)) { RECT r = {}; for (auto& h : w->hots) if (h.h == HStar) r = h.r; POINT p = {r.left, r.bottom}; ClientToScreen(w->hwnd, &p); w->BookmarkMenu(b.FindUrl(t->url)->id, p); return; }
  Bookmark n;
  n.id = b.NewId();
  n.title = t->title.empty() ? PrettyUrl(t->url) : t->title;
  n.url = t->url;
  b.bar.kids.push_back(n);
  b.Save();
  w->Redraw(true);
  Toast(w, L"Added to bookmarks. Press Ctrl+D again to change it.");
}

bool HandleKey(Window* w, UINT vk, bool ctrl, bool shift, bool alt, bool fromPage) {
  Tab* t = w->active;
  const int n = (int)w->tabs.size(), at = t ? w->Index(t) : 0;
  auto show = [&](int i) { if (i >= 0 && i < n) Activate(w, w->tabs[i].get()); return true; };

  if (!ctrl && !alt) {
    switch (vk) {
      case VK_F1: NewTab(w, L"feather://help", true); return true;
      case VK_F3: return Find(w, shift ? -1 : 1, fromPage);
      case VK_F5: if (t) Reload(t, shift); return true;
      case VK_F6: if (GetFocus() == w->edit && t && t->ctrl) t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); else w->FocusOmni(); return true;
      case VK_F10: { RECT r = {}; for (auto& h : w->hots) if (h.h == HMenu) r = h.r; POINT p = {r.right, r.bottom}; ClientToScreen(w->hwnd, &p); Post([w, p] { if (FindWindowOf(w->hwnd)) w->MainMenu(p); }); return true; }
      case VK_F11: if (!shift) { w->SetFull(!w->full); return true; } return false;
      case VK_F12: if (t && t->web) t->web->OpenDevToolsWindow(); return true;
      case VK_BROWSER_BACK: if (t) GoBack(t); return true;
      case VK_BROWSER_FORWARD: if (t) GoForward(t); return true;
      case VK_BROWSER_REFRESH: if (t) Reload(t, false); return true;
      case VK_BROWSER_HOME: if (t) Go(t, g.set.home.empty() ? L"feather://newtab" : g.set.home); return true;
      case VK_ESCAPE:
        if (shift) { if (t && t->web) { ComPtr<ICoreWebView2_6> w6; if (SUCCEEDED(t->web.As(&w6))) w6->OpenTaskManagerWindow(); } else OpenOwn(w, L"memory"); return true; }
        if (w->full && t && !t->fullscreen) { w->SetFull(false); return true; }
        if (t && t->loading && t->web) { t->web->Stop(); return true; }
        return false;
    }
    return false;
  }

  if (alt && !ctrl) {
    switch (vk) {
      case VK_LEFT: if (t) GoBack(t); return true;
      case VK_RIGHT: if (t) GoForward(t); return true;
      case VK_HOME: if (t) Go(t, g.set.home.empty() ? L"feather://newtab" : g.set.home); return true;
      case 'D': w->FocusOmni(); return true;
      case 'E': case 'F': { RECT r = {}; for (auto& h : w->hots) if (h.h == HMenu) r = h.r; POINT p = {r.right, r.bottom}; ClientToScreen(w->hwnd, &p); Post([w, p] { if (FindWindowOf(w->hwnd)) w->MainMenu(p); }); return true; }
      case 'T': if (shift) { w->FocusOmni(); return true; } return false;
      case VK_F4: PostMessageW(w->hwnd, WM_CLOSE, 0, 0); return true;
    }
    return false;
  }

  // Ctrl
  if (alt) return false;
  switch (vk) {
    case 'T': if (shift) ReopenClosed(w); else if (!w->popup) NewTab(w, L"", true); return true;
    case 'N': NewTab(NewWindow(w->profile, shift || (w->incognito && !shift)), L"", true); return true;
    case 'W': if (shift) PostMessageW(w->hwnd, WM_CLOSE, 0, 0); else if (t) CloseTab(t); return true;
    case VK_F4: if (t) CloseTab(t); return true;
    case VK_TAB: return show((at + (shift ? n - 1 : 1)) % n);
    case VK_NEXT: if (shift) { MoveTab(w, at, at + 1); return true; } return show((at + 1) % n);
    case VK_PRIOR: if (shift) { MoveTab(w, at, at - 1); return true; } return show((at + n - 1) % n);
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8':
      if (shift) return false;
      return show(vk - '1');
    case '9': if (shift) return false; return show(n - 1);
    case VK_NUMPAD1: case VK_NUMPAD2: case VK_NUMPAD3: case VK_NUMPAD4: case VK_NUMPAD5: case VK_NUMPAD6: case VK_NUMPAD7: case VK_NUMPAD8:
      return show(vk - VK_NUMPAD1);
    case VK_NUMPAD9: return show(n - 1);
    case 'L': if (shift) return false; w->FocusOmni(); return true;
    case 'K': case 'E': if (shift) return false; w->FocusOmni(); SetWindowTextW(w->edit, L""); return true;
    case 'R': if (t) Reload(t, shift); return true;
    case VK_F5: if (t) Reload(t, true); return true;
    case 'D':
      if (!shift) { BookmarkPage(w); return true; }
      else {
        Bookmark f;
        Bookmarks& b = w->profile->bookmarks;
        f.folder = true;
        f.id = b.NewId();
        f.title = L"Tabs";
        for (auto& x : w->tabs) if (!x->url.empty()) { Bookmark k; k.id = b.NewId(); k.url = x->url; k.title = x->title.empty() ? PrettyUrl(x->url) : x->title; f.kids.push_back(k); }
        if (!f.kids.empty()) { int c = (int)f.kids.size(); b.bar.kids.push_back(f); b.Save(); w->Redraw(true); Toast(w, Fmt(L"Bookmarked %d tabs in a folder called Tabs.", c)); }
        return true;
      }
    case 'H': if (shift) return false; OpenOwn(w, L"history"); return true;
    case 'J':
      if (shift) { if (t && t->web) t->web->OpenDevToolsWindow(); return true; }
      ShowDownloads(w);
      return true;
    case 'I': if (shift) { if (t && t->web) t->web->OpenDevToolsWindow(); return true; } return false;
    case 'C': return false;
    case 'O': if (shift) OpenOwn(w, L"bookmarks"); else OpenFile(w); return true;
    case 'B': if (!shift) return false; g.set.bookmarksBar = !g.set.bookmarksBar; g.set.Save(); for (auto& x : g.windows) { x->Layout(); x->Redraw(true); } return true;
    case 'M': if (!shift) return false; { RECT r = {}; for (auto& h : w->hots) if (h.h == HAvatar) r = h.r; POINT p = {r.right, r.bottom}; ClientToScreen(w->hwnd, &p); Post([w, p] { if (FindWindowOf(w->hwnd)) w->AvatarMenu(p); }); } return true;
    case VK_DELETE: if (!shift) return false; OpenOwn(w, L"clear"); return true;
    case 'U':
      if (shift) return false;
      if (t && Starts(t->url, L"http")) NewTab(w, L"view-source:" + t->url, true, -1, t);
      return true;
    case 'S':
      if (shift) return false;
      if (t && t->web) { ComPtr<ICoreWebView2_25> w25; if (SUCCEEDED(t->web.As(&w25))) w25->ShowSaveAsUI(nullptr); }
      return true;
    case 'F': return !shift && Find(w, 0, fromPage);
    case 'G': return Find(w, shift ? -1 : 1, fromPage);
    case 'P':
      if (fromPage && !shift) return false;
      if (t && t->web) { ComPtr<ICoreWebView2_16> w16; if (SUCCEEDED(t->web.As(&w16))) w16->ShowPrintUI(shift ? COREWEBVIEW2_PRINT_DIALOG_KIND_SYSTEM : COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER); }
      return true;
    case VK_ADD: case VK_OEM_PLUS: Zoom(t, 1); return true;
    case VK_SUBTRACT: case VK_OEM_MINUS: Zoom(t, -1); return true;
    case '0': case VK_NUMPAD0: Zoom(t, 0); return true;
  }
  return false;
}
