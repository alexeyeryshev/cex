# Third-party notices

The build links transcribe.cpp and ggml. The decoder, the spectrogram, and the search rules of Cex follow the
behavior of transcribe.cpp and Hex. The repository does not contain their source files; `scripts/fetch-engine.sh`
downloads the engine.

These files in `resources` come from Hex:

- the sounds in `sounds`; the three files in the `classic` folder have another format than the original files: 48 kHz and one channel
- the pictures of the app icon in `icons`, but not `icons/grail.png`, and the picture of a person in the first-run guide,
  `icons/onboarding/jay.png`

`bench/poster/icon.cpp` made `icons/grail.png` and `AppIcon.icns`, and `src/ui/glyph.cpp` draws the grail in the menu bar. The
hexagon of light in both follows the logo of Hex.

The shaders in `resources/hud.metal` follow the shaders of the HUD of Hex. The test data in `tests/data/release` comes from
the update protocol of Hex.

`resources/Inter.ttf` is a part of the font Inter, with the letters that the first-run guide needs and another name. Its
license is in `resources/Inter-LICENSE.txt`. `resources/Cinzel.ttf` is a part of the font Cinzel: the Latin letters in one
weight, for the titles of the Holy theme. Its license is in `resources/Cinzel-LICENSE.txt`.

| Project | Copyright | License |
|---|---|---|
| [Hex](https://github.com/anomalyco/hex) | 2026 Christopher Langton | MIT |
| [transcribe.cpp](https://github.com/anomalyco/transcribe.cpp) | 2026 The transcribe.cpp authors | MIT |
| [ggml](https://github.com/ggml-org/ggml), in transcribe.cpp | 2023-2026 The ggml authors | MIT |
| [miniz](https://github.com/richgel999/miniz), in transcribe.cpp | 2013-2014 RAD Game Tools and Valve Software, 2010-2014 Rich Geldreich and Tenacious Software LLC | MIT |
| [Silero VAD](https://github.com/snakers4/silero-vad), in transcribe.cpp | 2020-present Silero Team | MIT |
| [Inter](https://github.com/rsms/inter) | 2016 The Inter Project Authors | SIL Open Font License 1.1 |
| [Cinzel](https://github.com/NDISCOVER/Cinzel) | 2020 The Cinzel Project Authors | SIL Open Font License 1.1 |

## Models

The app contains no model. It downloads a model from Hugging Face after the user selects it, and the clean-up model from the
releases of Hex. `src/models/catalog.cpp` has the address of each file. Each model has its own license:

| Model | License |
|---|---|
| Parakeet Unified English 0.6B, by NVIDIA | [NVIDIA Open Model License](https://www.nvidia.com/en-us/agreements/enterprise-software/nvidia-open-model-license/) |
| Cohere Transcribe 2.0, by Cohere | [Apache License 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| Cleanup Tagger, by Hex, from ModernBERT by Answer.AI | [Apache License 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| All other models | Read the page of the model on Hugging Face. |

## MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
