# Vecto

Vecto is a non-destructive 2D vector design and motion application for Windows and Linux, written in C++20 with Qt and Skia.

It combines hierarchy-based workflows (objects, generators, modifiers, Fields and effects) with precise vector drawing and a full animation timeline. Documents store what you made; everything else is evaluated live and stays editable.

## Building

See [BUILDING.md](BUILDING.md). To help out, see [CONTRIBUTING.md](CONTRIBUTING.md).

## Source layout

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
