# Vecto

**A free, open-source design and motion app for Windows and Linux.**

Draw, generate, paint, rig, simulate and animate in one document. Every shape, modifier, effect, clone and keyframe stays editable until you export.

**[Website](https://aydinyanik.github.io/vecto-website/)** · [Download](https://github.com/aydinyanik/vecto/releases) · [Microsoft Store](https://apps.microsoft.com/detail/9NH9T7VRQRLD) · [Tutorials](https://aydinyanik.github.io/vecto-website/tutorials.html) · [FAQ](https://aydinyanik.github.io/vecto-website/faq.html) · [Discord](https://discord.gg/h2N8R77TS) · [Support Vecto](#support-vecto)

![GPU particles with depth of field in a 3D Layer](.github/screenshots/particles.jpg)

## What is Vecto?

Vecto combines vector drawing, motion graphics and character animation in one app. It is fully procedural: modifiers, effects, clones and Booleans are live layers above your artwork. The original shape is always underneath, so you can change, reorder or remove any step, even late in a project.

## What you can do

- **Draw and paint:** shapes, Pen, Pencil, Shape Builder, vector brushes and textured paint brushes.
- **Reshape without losing the original:** bend, twist, wave and taper artwork with modifiers you can stack and reorder.
- **Generate:** build patterns and layouts with Cloners, packing, growth and live Booleans.
- **Drive anything with Fields:** use a gradient, noise, an image, a painted mask, sound or the motion in a video to control a property across the canvas.
- **Reuse:** Instances and Global swatches update everywhere when you edit the master.
- **Add effects:** split one object's effects into branches with their own masks, without copying the object.
- **Connect properties:** read, combine and write values with the node graph.
- **Animate:** keys, curves, clips, shape tweens and storyboards in one timeline.
- **Rig characters:** pose with FK and IK, bind artwork to meshes and export to game engines.
- **Simulate:** rigid bodies, liquids, ropes and grains that you can bake to ordinary keys.
- **Work in 3D:** millions of GPU particles, streaks, trails and camera blur inside 3D Layers.
- **Track footage:** follow points, surfaces and cameras, then attach artwork to the video.
- **Automate:** control Vecto from Python or an AI assistant through its MCP server.

## Screenshots

| Generate | Animate |
| --- | --- |
| ![Words packed and swirled with live generators and modifiers](.github/screenshots/packing.jpg) | ![Character animation with an F-curve and easing presets](.github/screenshots/animation.jpg) |
| **Rig** | **Track** |
| ![Painting bone weights on a starfish character](.github/screenshots/rig.jpg) | ![Camera track and 3D mesh of a street, made from video](.github/screenshots/tracker.jpg) |

## Status

Vecto is in beta. Expect bugs, and keep copies of important work.

- **Windows:** get Vecto from the [Microsoft Store](https://apps.microsoft.com/detail/9NH9T7VRQRLD). The Store version is signed, so Windows will not warn you, and it updates automatically. Or download the zip from [Releases](https://github.com/aydinyanik/vecto/releases), extract it and start `Vecto.exe`. The zip is not code-signed, so Windows may warn you the first time; the release page explains what to do.
- **Linux:** download the AppImage from [Releases](https://github.com/aydinyanik/vecto/releases), make it executable and start it. Or extract the `.tar.gz` and start `bin/Vecto`. You need glibc 2.39 or newer (Ubuntu 24.04, Linux Mint 22, Debian 13, Fedora 40, or newer).
- **macOS:** there is no version yet.

Found a problem? [Open an issue](https://github.com/aydinyanik/vecto/issues).

## Building and contributing

[BUILDING.md](BUILDING.md) explains how to build Vecto from source, and [CONTRIBUTING.md](CONTRIBUTING.md) how to send a change. Vecto is written in C++20 with Qt and Skia.

### Source layout

| Folder | Contents |
| --- | --- |
| `src`, `include` | Application, document model, evaluator, renderer and UI |
| `rust` | Text and SVG bridges |
| `python` | Python API and MCP server |
| `runtime` | Game character runtime (MIT, see `runtime/LICENSE`) |
| `assets` | Icons, brushes, fonts and environment textures |
| `docs/help`, `docs/sdk` | User help and Python API documentation |
| `cmake`, `tools` | Build files and dependency setup |

## License

Vecto is licensed under the [GNU General Public License v3.0](LICENSE) with an [exception for linking to NVIDIA CUDA and OptiX](LICENSE-EXCEPTION.md). `runtime` is MIT licensed. Third-party components keep their own licenses, listed in `licenses/`.

## Support Vecto

Vecto is free and open source. If you would like to support its development:

- [Become a member on Patreon](https://patreon.com/vecto2d)
- [Donate via PayPal](https://www.paypal.com/donate/?hosted_button_id=BBHM3AD4HWZ5N), or scan this code with your phone:

<a href="https://www.paypal.com/donate/?hosted_button_id=BBHM3AD4HWZ5N"><img src=".github/donate-qr.png" width="200" height="200" alt="QR code that opens the Vecto donation page on PayPal"></a>
