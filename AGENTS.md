# HX-IDM

Qt 6 / QML, C++20 multi-protocol download manager, feature parity with FluxDown, plugin-first.

- Read `docs/ARCHITECTURE.md` first. `include/hxidm/*.h` is the contract; change it only in a PR that says why and
  updates every implementer.
- One module per directory, one owner per directory (ARCHITECTURE §9). Never edit another module's files.
- UI components come only from HX-UI-Qt (pinned tag). A missing component goes to HX-UI-Qt first.
- No raw colours / radii / durations in QML: `Theme.*` only.
- Every module: Qt Test under `tests/<module>/`, registered with ctest. Tests hit real behaviour
  (a local HTTP server, a local torrent swarm), not mocks of our own types.
- Build: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`.
  `-DHXIDM_BUILD_APP=OFF` builds without fetching HX-UI-Qt.
- Comments and docs in Chinese or English, short; no commented-out code.
