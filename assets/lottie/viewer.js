'use strict';
(() => {
  const $ = id => document.getElementById(id);
  let animation, serial = -1, manifest, loading = false, width = 0, height = 0, fps = 30;
  let playing = false, compare = false, referenceTimer = 0, referenceKey = '';
  const status = message => { $('status').textContent = message; };
  // Interface colors only; the inspection background and artwork never follow the theme.
  function applyTheme(theme) {
    if (!theme?.colors) return;
    const root = document.documentElement.style;
    for (const [name, value] of Object.entries(theme.colors)) if (/^#[0-9a-f]{6}$/i.test(value)) root.setProperty(`--${name}`, value);
    root.setProperty('color-scheme', theme.light ? 'light' : 'dark');
    document.documentElement.dataset.theme = theme.name;
  }
  function fit() {
    if (!width || !height) return;
    const area = document.querySelector('main'), columns = compare ? 2 : 1, caption = compare ? 24 : 0;
    const scale = $('zoom').value === 'actual' ? 1 : Math.max(.01, Math.min((area.clientWidth - 40 - (columns - 1) * 20) / columns / width, (area.clientHeight - 40 - caption) / height));
    for (const id of ['stage', 'referenceStage']) {
      const stage = $(id);
      stage.style.width = `${width * scale}px`;
      stage.style.height = `${height * scale}px`;
      // Center on physical pixels without a CSS transform that resamples the SVG
      // compositing layer, particularly important for Actual pixels inspection.
      stage.style.left = stage.style.top = '0px';
      const bounds = stage.getBoundingClientRect(), dpr = window.devicePixelRatio || 1;
      stage.style.left = `${Math.round(bounds.left * dpr) / dpr - bounds.left}px`;
      stage.style.top = `${Math.round(bounds.top * dpr) / dpr - bounds.top}px`;
    }
  }
  // Final comparison: on demand while paused, snapped to a source frame so both views
  // show the same instant. Frames come from the analyzed capture of this candidate.
  function showCompare(value) {
    compare = value && Boolean(manifest?.reference);
    $('compare').checked = compare;
    $('referenceView').hidden = !compare;
    $('playerView').classList.toggle('comparing', compare);
    if (compare) play(false);
    fit(); requestReference();
  }
  function requestReference() {
    clearTimeout(referenceTimer);
    if (!compare || !animation || playing) return;
    referenceTimer = setTimeout(async () => {
      const source = manifest.source;
      const sourceFrame = Math.min(source.end, Math.max(source.start, Math.round(source.start + animation.currentFrame * source.fps / fps)));
      const frame = Math.max(0, Math.min((sourceFrame - source.start) * fps / source.fps, Number($('scrub').max)));
      animation.goToAndStop(frame, true); showFrame(frame);
      const key = `${serial}/${sourceFrame}`;
      if (key === referenceKey) return;
      referenceKey = key;
      const label = $('referenceLabel');
      label.textContent = `Vecto Final · rendering source frame ${sourceFrame}…`;
      try {
        // The host renders and keeps the frame; the image then loads it from that bounded cache.
        const response = await fetch(`reference/${key}.png`, { cache: 'no-store' });
        if (!response.ok) throw new Error(await response.text());
        if (key !== referenceKey) return;
        await new Promise((resolve, reject) => {
          $('reference').onload = resolve; $('reference').onerror = () => reject(new Error('the frame was retired; pause again'));
          $('reference').src = `reference/${key}.png`;
        });
        if (key !== referenceKey) return;
        label.textContent = `Vecto Final · source frame ${sourceFrame} (artboard time ${(sourceFrame / source.fps).toFixed(2)} s) · revision ${manifest.revision} · ` +
          'linear-light compositing, sRGB PNG; the player composites in sRGB';
      } catch (error) {
        if (key === referenceKey) { referenceKey = ''; label.textContent = `Vecto Final unavailable — ${error.message}`; }
      }
    }, 150);
  }
  function showFrame(frame) {
    $('scrub').value = String(frame);
    $('time').textContent = `${(frame / fps).toFixed(2)} s / frame ${frame.toFixed(2)}`;
  }
  function applyFocus() {
    document.querySelectorAll('#animation g.focused').forEach(node => node.classList.remove('focused'));
    if (manifest?.focus) document.querySelectorAll('#animation g[id]').forEach(node => {
      if (node.id === `vecto-${manifest.focus}`) node.classList.add('focused');
    });
  }
  function play(value) {
    playing = value; $('play').textContent = value ? 'Pause' : 'Play';
    if (animation) value ? animation.play() : animation.pause();
    if (!value) requestReference();
    else if (compare) $('referenceLabel').textContent = 'Vecto Final · pause to compare the current frame';
  }
  async function update() {
    if (loading) return;
    loading = true;
    try {
      const response = await fetch('manifest', { cache: 'no-store' });
      if (!response.ok) throw new Error(`Manifest HTTP ${response.status}`);
      manifest = await response.json();
      applyTheme(manifest.theme);
      status(manifest.stale ? 'Stale — source or quality changed. Use Analyze / Refresh in Vecto to convert a new candidate.' : 'Connected — measured candidate; inspection background is not exported.');
      if (manifest.candidate && serial !== manifest.serial) {
        const response = await fetch(manifest.candidate, { cache: 'no-store' });
        if (!response.ok) throw new Error(`Candidate HTTP ${response.status}`);
        const data = await response.json();
        if (!window.lottie) throw new Error('Bundled lottie-web player failed to load');
        const seconds = animation ? animation.currentFrame / fps : 0;
        width = data.w; height = data.h; fps = data.fr;
        const frame = Math.max(0, Math.min(seconds * fps, data.op - data.ip - .001));
        if (animation) animation.destroy();
        $('animation').replaceChildren();
        animation = lottie.loadAnimation({ container: $('animation'), renderer: 'svg', loop: $('loop').checked,
          autoplay: false, animationData: data, ...(manifest.assetsPath ? { assetsPath: manifest.assetsPath } : {}), rendererSettings: { progressiveLoad: false, preserveAspectRatio: 'xMidYMid meet' } });
        animation.addEventListener('DOMLoaded', () => { animation.goToAndStop(frame, true); play(playing); applyFocus(); requestReference(); });
        animation.addEventListener('data_failed', () => status('Player could not decode the candidate. See the native export report.'));
        animation.addEventListener('error', event => status(`Player error: ${event.message || event.type}`));
        animation.addEventListener('enterFrame', event => showFrame(event.currentTime));
        animation.addEventListener('complete', () => play(false));
        animation.setSpeed(Number($('speed').value));
        $('scrub').max = String(Math.max(0, data.op - data.ip - .001));
        $('info').textContent = `${manifest.name} · ${width} × ${height} px · ${fps} fps · ${((data.op - data.ip) / fps).toFixed(2)} s · ${manifest.target} · ${manifest.quality} quality · revision ${manifest.revision} · ${manifest.bytes.toLocaleString()} raw bytes`;
        serial = manifest.serial; referenceKey = ''; fit(); showFrame(frame);
      }
      $('compare').disabled = !manifest.reference;
      $('compare').parentElement.title = manifest.reference ? 'Render the same instant with Vecto\'s Final output renderer, on demand while paused' :
        'Final comparison needs a whole-artboard candidate analyzed in this Vecto session';
      if (compare && !manifest.reference) showCompare(false);
      applyFocus();
    } catch (error) {
      status(`Disconnected or preview unavailable — ${error.message}. Reopen Preview in Vecto.`);
    } finally { loading = false; }
  }
  $('play').addEventListener('click', () => play(!playing));
  $('scrub').addEventListener('input', () => { play(false); animation?.goToAndStop(Number($('scrub').value), true); showFrame(Number($('scrub').value)); requestReference(); });
  $('compare').addEventListener('change', () => showCompare($('compare').checked));
  $('loop').addEventListener('change', () => { if (animation) animation.loop = $('loop').checked; });
  $('speed').addEventListener('change', () => animation?.setSpeed(Number($('speed').value)));
  $('zoom').addEventListener('change', fit);
  $('background').addEventListener('change', () => { $('stage').className = $('referenceStage').className = $('background').value; });
  $('refresh').addEventListener('click', update);
  window.addEventListener('resize', fit);
  document.addEventListener('keydown', event => {
    if (event.code === 'Space' && !['INPUT', 'SELECT', 'BUTTON', 'A'].includes(event.target.tagName)) { event.preventDefault(); play(!playing); }
  });
  update(); setInterval(update, 1000);
})();
