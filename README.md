# SPECTRA | HARMONIQ: Parallel Tone Engine

A mastering equalizer whose bands run in parallel and sum back into the dry
signal like a classic passive EQ. Every band can work on the full stereo
signal, the Mid, the Side, or Mid and Side with separate settings.

Status: early development. macOS (AU, VST3) first; AAX and Windows later.

## Building (macOS)

Needs CMake 3.22+, Ninja and Xcode command-line tools. JUCE and GoogleTest are
fetched automatically.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSH_COPY_PLUGIN=ON
cmake --build build
ctest --test-dir build
```

With `SH_COPY_PLUGIN=ON` the AU and VST3 are copied into
`~/Library/Audio/Plug-Ins/` after each build. Unsigned development builds are
fine for local testing.

## Installer (macOS)

Every merge to `main` builds an installer for the AU and VST3 (universal, into
`/Library/Audio/Plug-Ins/`), under Artifacts on the workflow run's page. A tag
like `v1.0.0` also publishes it as a GitHub Release. Both are signed and
notarized once the signing secret is set up: see
[packaging/README.md](packaging/README.md).

To build one on your own Mac: `packaging/build_installer.sh`.

The version comes from `project()` in `CMakeLists.txt`. Raise it (at least the
last number) for every build you install for testing: macOS and DAWs cache Audio
Units by version, and can keep loading an older copy otherwise.

## Layout

| Path | What |
|---|---|
| `source/dsp/` | Plain C++ DSP core (no JUCE), unit tested |
| `source/` | JUCE plugin: parameters, processor, editor |
| `tests/` | GoogleTest suites for the DSP and the processor |
| `prototype/` | Python reference for the parallel summing math, with plots |
