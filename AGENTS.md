# Nau Editor

## Find the implementation and its test

| Area | Source directory | Build target | Check |
|---|---|---|---|
| Qt widgets, commands, inspector, project browser | [Editor core](editor/source/editor-core) | `NauEditorCore` | `NauEditorUnitTests` covers the command stack, file operations and settings. `NauEditorUiTests` exercises the flow layout. |
| Viewport input, selection, gizmos and the running engine | [Engine bridge](editor/source/editor-engine/src) | `NauEditorEngine` | Open a scene in `NauEditor` and repeat the viewport interaction. |
| Scene editing and USD synchronization | [Scene editor](editor/source/modules/nau-scene-editor) and [USD synchronizer](editor/source/modules/usd-asset-editor-synchronizer) | `NauSceneEditor` and `NauUsdSceneSynchronizer`, respectively | For camera transforms use `NauCameraTransformTests`. For scene edits, check the result in the viewport and after reopening the scene. |
| Startup and deployment | [Application entry point](editor/source/editor) | `NauEditor` | Launch the built application and open a project. |

Other asset editors have sibling directories under `editor/source/modules`. Read the module's `CMakeLists.txt` for its target name. When adding a C++ file, update explicit source lists or rerun configure for targets that use `nau_collect_files`. Follow the [editor style guide](documents/code-style.md).

## Build against the engine checkout

The editor uses `NAU_ROOT_DIR` when defined and otherwise reads the environment variable `NAU_ENGINE_SOURCE_DIR`. It passes the selected **source tree** to `add_subdirectory` with `NauEngine` as its binary directory. To diagnose an API mismatch, compare that checkout's `git rev-parse HEAD` with the revision recorded in `.enginehash`. Engine samples and tools stay enabled to supply shaders and assets. [Root CMake configuration](CMakeLists.txt) · [Engine revision](.enginehash)

Run PowerShell from the editor root. On fresh clones, run `git submodule update --init --recursive` in **both** repositories. Use VS 2022 x64, MSVC v143 and the Windows 10 SDK. Set `VCPKG_ROOT` to a bootstrapped vcpkg installation. Engine code generation needs Python 3.10+ with `cymbal` and `clang`, plus LLVM/libclang.

Use CMake 3.25 or newer: the presets use schema version 5 (3.25+) and the build calls `cmake_path()` (3.20+). Point `CMAKE_PREFIX_PATH` at a Qt 6 MSVC kit with the [required components](cmake/defaults/Packages.cmake). Put the kit's `bin` on `PATH` for test discovery and execution.

```powershell
$engine = (Resolve-Path '../NauEnginePublic').Path
cmake --preset win_vs2022_x64_dll "-DNAU_ROOT_DIR=$engine"
cmake --build --preset 'VS Debug Dll' --target NauEditor
```

The DLL preset enables engine USD targets such as `NauUsdFormat` that `NauEditor` depends on. For a module edit, build its target first. Build `NauEditor` for an application smoke test, then launch `.\build\win_vs2022_x64_dll\Debug\NauEditor\NauEditor.exe`. The default all-target build also includes the installer.

## Verify the affected behavior

The following example builds the editor unit tests and runs one command-stack case. Use the actual binary directory if the checkout was configured with `-B`.

```powershell
$buildDir = 'build/win_vs2022_x64_dll'
cmake --build "$buildDir" --config Debug --target NauEditorUnitTests
ctest --test-dir "$buildDir/editor/tests/source/editor/unit" -C Debug -R '^NauCommandStackTests\.newCommandStackIsEmpty$' --no-tests=error --output-on-failure
```

Use `-N` in that CTest directory to list cases for the feature you changed. The unit runner compiles selected editor sources directly, so also build the owning production target. For camera transforms, build `NauCameraTransformTests` and filter on `^CameraTransform\.` in the same directory. CMake adds this target when both `NauKernel` and USD's `gf` are available. [Unit test targets](editor/tests/source/editor/unit/CMakeLists.txt)

The Qt UI tests have a separate runner. Build `NauEditorUiTests` and launch `& "$buildDir/Debug/NauEditorUiTests/NauEditorUiTests.exe"` directly. [UI test target](editor/tests/source/editor/ui/CMakeLists.txt)

If a fix reaches into NauEnginePublic or changes an engine API or asset format shared with the editor, run the corresponding test in the standalone engine build. The editor sets `NAU_CORE_TESTS` to `OFF`. Rebuild the editor consumer against the same engine checkout and verify the original editor workflow.

## Recognize build side effects

Configure copies files from `editor/external/*config` into dependency submodules. Edit the corresponding overlay for a dependency build change. Building `NauEditor` can refresh `translations/editor_en.ts`, `translations/editor_ru.ts` and the shader cache under `projects/base`. Compare Git status before and after the build so the patch includes only intended changes and preserves existing local work.
