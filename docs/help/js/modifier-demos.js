/* Guided production-evaluated examples. No modifier math or document state lives here. */
(() => {
  "use strict";
  const cleanup = [];
  const data = new Map();
  const pending = new Map();
  window.vectoHelpAnimation = (id, animation) => {
    data.set(id, animation);
    while (data.size > 3) data.delete(data.keys().next().value);
    pending.get(id)?.(animation);
    pending.delete(id);
  };
  const script = (url) => new Promise((resolve, reject) => {
    const element = document.createElement("script");
    element.src = url;
    element.onload = () => { element.remove(); resolve(); };
    element.onerror = () => { element.remove(); reject(new Error("This preview asset could not be opened.")); };
    document.head.append(element);
  });
  let player;
  const load = async (base, id, lottie) => {
    if (lottie) await (player ??= script(base + "lottie_svg.min.js"));
    if (data.has(id)) return data.get(id);
    let receive;
    const ready = new Promise(resolve => { receive = resolve; });
    pending.set(id, receive);
    try { await script(base + id + ".js"); }
    catch (error) { pending.delete(id); throw error; }
    return ready;
  };
  for (const root of document.querySelectorAll(".modifier-demo")) {
    const demos = JSON.parse(root.querySelector(".demo-config").textContent);
    const find = (selector) => root.querySelector(selector);
    const select = find("select");
    const slider = find('input[type="range"]');
    const play = find(".demo-play");
    const original = find(".demo-original");
    const poster = find(".demo-poster");
    let demo = demos[0], animation, generation = 0, started = false, playing = false;
    const label = (value) => typeof value === "boolean" ? (value ? "On" : "Off") :
      typeof value === "number" ? (value * demo.displayScale).toLocaleString(undefined, {maximumFractionDigits: 1}) + demo.suffix :
      value.replaceAll("_", " ").replaceAll("-", " ");
    const update = (frame) => {
      slider.value = frame;
      let value = demo.keys[0].value;
      if (demo.discrete) {
        for (const key of demo.keys) if (frame >= key.frame) value = key.value;
      } else {
        const last = demo.keys.at(-1);
        value += (last.value - value) * Math.min(1, frame / demo.frames);
      }
      const text = demo.label + ": " + label(value) + (demo.time ? " · " + (frame / demo.fps).toFixed(1) + " s" : "");
      find(".demo-value").textContent = text;
      slider.setAttribute("aria-valuetext", text);
      if (demo.cage.width) {
        const cage = {...demo.cage};
        if (demo.property.startsWith("bend.")) cage[demo.property.slice(5)] = value;
        cage.x = cage.x * demo.viewport.scale + demo.viewport.x;
        cage.y = cage.y * demo.viewport.scale + demo.viewport.y;
        cage.width *= demo.viewport.scale;
        cage.height *= demo.viewport.scale;
        const rect = find(".demo-cage rect");
        for (const field of ["x", "y", "width", "height"]) rect.setAttribute(field, cage[field]);
        const {x, y, width: w, height: h} = cage;
        const vertical = cage.axis === "vertical";
        const line = (t) => vertical ? `M${x} ${y + h*t}h${w}` : `M${x + w*t} ${y}v${h}`;
        find(".demo-cage path").setAttribute("d", line(cage.start) + line(cage.end) +
          (vertical ? `M${x+w/2} ${y}v${h}` : `M${x} ${y+h/2}h${w}`));
      }
    };
    const pause = () => { animation?.pause(); playing = false; play.textContent = "Play"; };
    const activate = async (id, initialFrame = 45) => {
      const token = ++generation;
      root.dataset.ready = "";
      pause(); animation?.destroy(); animation = undefined;
      demo = demos.find(item => item.id === id) ?? demos[0];
      select.value = demo.id;
      select.title = demo.description;
      find(".demo-description").textContent = demo.description;
      find(".demo-note").textContent = demo.note;
      find(".demo-help").href = demo.help;
      find(".demo-format").textContent = demo.playback === "lottie" ? "Lottie · vector playback" : "Evaluated SVG frames · 30 fps";
      find(".demo-cage-toggle").hidden = !demo.cage.width;
      find(".demo-cage").toggleAttribute("hidden", !demo.cage.width || !find(".demo-show-cage").checked);
      original.src = root.dataset.demoBase + demo.id + "-original.svg";
      poster.src = root.dataset.demoBase + demo.id + "-45.svg";
      poster.hidden = false;
      play.disabled = true;
      slider.disabled = true;
      find(".demo-reset").disabled = true;
      try {
        update(initialFrame);
        const animationData = await load(root.dataset.demoBase, demo.id, demo.playback === "lottie");
        if (token !== generation) return;
        slider.step = demo.playback === "lottie" ? "0.25" : "1";
        if (animationData.format === "svg-frames") {
          const image = document.createElement("img");
          image.alt = "Vecto-evaluated modifier result";
          find(".demo-animation").replaceChildren(image);
          let frame = initialFrame, request, previous;
          const seek = (value) => {
            frame = Math.max(0, Math.min(demo.frames, Math.round(value)));
            image.src = "data:image/svg+xml;charset=utf-8," + encodeURIComponent(animationData.frames[frame]);
            update(frame);
          };
          const tick = (now) => {
            const elapsed = now - previous;
            if (elapsed >= 1000/demo.fps) {
              seek((frame + Math.floor(elapsed * demo.fps / 1000)) % (demo.frames + 1));
              previous += Math.floor(elapsed * demo.fps / 1000) * 1000 / demo.fps;
            }
            request = requestAnimationFrame(tick);
          };
          animation = {pause: () => cancelAnimationFrame(request), goToAndStop: seek,
            play: () => { previous = performance.now(); request = requestAnimationFrame(tick); },
            destroy: () => { cancelAnimationFrame(request); image.remove(); }};
          seek(initialFrame);
          await image.decode();
          if (token !== generation) return;
          poster.hidden = true; play.disabled = false; slider.disabled = false;
          find(".demo-reset").disabled = false; root.dataset.ready = demo.id;
          return;
        }
        animation = window.lottie.loadAnimation({container: find(".demo-animation"), renderer: "svg",
          loop: true, autoplay: false, animationData: structuredClone(animationData),
          rendererSettings: {progressiveLoad: false, preserveAspectRatio: "xMidYMid meet"}});
        animation.addEventListener("DOMLoaded", () => {
          if (token !== generation) return;
          animation.goToAndStop(initialFrame, true);
          poster.hidden = true; play.disabled = false; slider.disabled = false;
          find(".demo-reset").disabled = false;
          root.dataset.ready = demo.id;
        });
        animation.addEventListener("enterFrame", () => {
          if (token === generation) update(Math.min(demo.frames, animation.currentFrame));
        });
        animation.addEventListener("data_failed", () => { find(".demo-note").textContent = "Preview could not be loaded."; });
      } catch (error) {
        if (token === generation) find(".demo-note").textContent = error.message;
      }
    };
    select.addEventListener("change", () => activate(select.value));
    play.addEventListener("click", () => {
      if (!animation) return;
      if (playing) pause();
      else { playing = true; play.textContent = "Pause"; animation.play(); }
    });
    slider.addEventListener("input", () => { pause(); animation?.goToAndStop(Number(slider.value), true); update(Number(slider.value)); });
    find(".demo-reset").addEventListener("click", () => { pause(); animation?.goToAndStop(0, true); update(0); });
    find(".demo-show-original").addEventListener("change", (event) => { original.hidden = !event.target.checked; });
    find(".demo-show-cage").addEventListener("change", (event) => { find(".demo-cage").toggleAttribute("hidden", !event.target.checked); });
    const onVisibility = () => { if (document.hidden) pause(); };
    document.addEventListener("visibilitychange", onVisibility);
    for (const button of document.querySelectorAll(".demo-jump")) {
      button.addEventListener("click", () => {
        const match = demos.find(item => item.property === button.dataset.property && item.kind === demo.kind) ??
          demos.find(item => item.property === button.dataset.property);
        if (!match) return;
        started = true; activate(match.id);
        root.scrollIntoView({behavior: matchMedia("(prefers-reduced-motion: reduce)").matches ? "instant" : "smooth", block: "start"});
        select.focus({preventScroll: true});
      });
    }
    // All examples start paused, including when reduced motion is preferred.
    const observer = new IntersectionObserver(entries => {
      if (entries[0].isIntersecting && !started) { started = true; activate(demo.id); }
      else if (!entries[0].isIntersecting) pause();
    });
    observer.observe(root);
    cleanup.push(() => {
      ++generation;
      observer.disconnect();
      pause(); animation?.destroy();
      document.removeEventListener("visibilitychange", onVisibility);
    });
  }
  const pagePath = location.pathname;
  const navigation = window.location$?.subscribe(destination => {
    if (destination.pathname === pagePath) return;
    cleanup.forEach(dispose => dispose());
    navigation.unsubscribe();
  });
})();
