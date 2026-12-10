/* Preserve the sidebar through Zensical's instant navigation and offline loads. */
(() => {
  "use strict";
  const root = new URL("../", document.currentScript.src);
  const key = "vecto-help-navigation:" + root.href;
  const findSidebar = () => document.querySelector(".md-sidebar--primary .md-sidebar__scrollwrap");
  let saved;
  try { saved = JSON.parse(sessionStorage.getItem(key)); } catch { /* Local storage is optional. */ }
  const restore = () => {
    const sidebar = findSidebar();
    if (!sidebar || !saved || !Number.isFinite(saved.top) || !Array.isArray(saved.expanded)) return;
    for (const toggle of sidebar.querySelectorAll("input.md-nav__toggle")) {
      if (saved.expanded.includes(toggle.id)) toggle.checked = true;
    }
    const top = saved.top;
    sidebar.scrollTop = top;
    // Run after the theme's layout/active-link centering, without animating the list.
    requestAnimationFrame(() => requestAnimationFrame(() => { sidebar.scrollTop = top; }));
  };
  const save = () => {
    const sidebar = findSidebar();
    if (!sidebar) return;
    saved = {
      top: sidebar.scrollTop,
      expanded: [...sidebar.querySelectorAll("input.md-nav__toggle:checked")].map(toggle => toggle.id)
    };
    try { sessionStorage.setItem(key, JSON.stringify(saved)); } catch { /* Navigation still works. */ }
  };
  document.addEventListener("click", event => {
    const link = event.target.closest("a[href]");
    if (!link || event.defaultPrevented || event.button !== 0 || event.ctrlKey ||
        event.metaKey || event.shiftKey || event.altKey || link.hasAttribute("download") ||
        (link.target && link.target !== "_self")) return;
    const target = new URL(link.href);
    if (target.href.startsWith(root.href) && target.pathname !== location.pathname) save();
  }, true);
  if (window.document$) window.document$.subscribe(restore);
  else restore();
  window.addEventListener("pageshow", restore);
})();
