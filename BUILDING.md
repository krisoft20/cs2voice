# Building

You need Visual Studio 2022 or newer with the C++ desktop workload, and Node.js.

```
build.cmd ui
build.cmd release
```

The exe is `build\release\bin\Release\cs2voice.exe`. `build.cmd dist` puts it with its SHA-256 in `dist\`.
`build.cmd vs` makes a Visual Studio solution, and `build.cmd check` runs the tests.

The demo parser, the zstd and bzip2 decoders (`core/parser/demo/zstdx.cpp`, `bz2x.cpp`) and the readers for the
game's files and map geometry are written for this project. Voice is Opus, decoded by WebView2. The only outside
code is the WebView2 SDK in `third_party/webview2`.
