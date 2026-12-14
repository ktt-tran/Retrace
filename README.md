# Veritas 3D — Forensic Scene Reconstruction & Behavioral Simulation Suite

Offline-first desktop application (C++20 / Qt 6 + local Python worker) that implements the MVP of
`Veritas3D_PRD-v2.md`: encrypted case files with SHA-256 chain of custody, photo-to-3D reconstruction,
spatial evidence pins, laser ruler and trajectory error cones, articulated mannequins on a multi-track
timeline, witness-statement → timeline parsing, sun/moon lighting, and a courtroom PDF dossier.

Nothing leaves the machine: no cloud APIs, no network calls.

![Orbit view of the demo case](docs/screenshot_orbit.png)

## Quick start

### Windows 10/11 (target platform)

Prerequisites: Visual Studio 2022 (Desktop C++), CMake ≥ 3.21, Ninja, [vcpkg](https://github.com/microsoft/vcpkg)
(`VCPKG_ROOT` set), Python 3.11.

```powershell
# from a "x64 Native Tools" prompt
cmake --preset windows-msvc           # vcpkg installs qtbase, sqlcipher, assimp (first run takes a while)
cmake --build --preset windows-msvc
python -m pip install -r worker\requirements.txt
build\windows\Veritas3D.exe
# self-contained folder with Qt DLLs:
cmake --install build\windows --prefix dist
```

### Linux (development / CI)

```bash
sudo apt install qt6-base-dev libqt6opengl6-dev libsqlcipher-dev libassimp-dev ninja-build xvfb
pip install -r worker/requirements.txt
cmake --preset linux && cmake --build --preset linux
xvfb-run -a ctest --preset linux          # 5 C++ suites (test_ui needs a display)
python -m pytest worker/tests            # 11 worker tests
./build/linux/Veritas3D
```

### Try the demo case

```bash
Veritas3D --demo-case ./demo-cases        # TRAINING case, passphrase: demo-passphrase
# headless automation used for the screenshots/report in docs/:
Veritas3D --demo-case ./demo --time 14 --camera top --screenshot top.png --report dossier.pdf --quit
# training setup: one hidden clue, a rubric, a hypothesis branch and a graded student
Veritas3D --demo-case ./demo --training-demo --camera top --report training.pdf
Veritas3D --demo-case ./demo --training-demo --student "Jordan Lee"   # see the scene as that student
```

The demo builds a metric 6 × 8 m furnished room (with a 203.2 cm doorway for calibration practice),
calibrates scale on the doorway, places four evidence placards, a ruler and a trajectory, imports a
witness statement into the vault, and runs the narrative parser to create two actors and draft keyframes.

## Workflow

1. **Case → New Case…** choose Forensic or Training mode and a passphrase (AES-256 via SQLCipher).
   Creates `<Title>.vcase/` with `case.vdb`, `vault/`, `models/`.
2. **Upload Evidence…** (or drag & drop): each file is SHA-256 hashed, copied to `vault/<uuid>_<name>`,
   re-hashed, set read-only and logged. *Verify All Hashes* re-checks every vault copy.
3. **Scene → Generate 3D Environment from Photos…** runs COLMAP + OpenMVS (or Meshroom) through the worker,
   with live progress. *Scene → Import Existing Mesh* accepts .glb/.gltf/.obj/.ply/.fbx.
4. **Calibrate Scale**: click two points of a known distance, enter the real value. Markers, measurements and
   keyframes are rescaled with the scene, and the change is audited.
5. **Pin Evidence / Laser Ruler / Trajectory Ray**: click surfaces (exact ray–triangle hits). Link placards to
   evidence files in Properties; set the trajectory error cone (default ±2.5°) to see the origin zone.
6. **Spawn Actor** on the floor, then key positions/actions at the playhead, or click the floor to place
   keyframes; walking paths route around furniture. *Pose right/left hand* sets IK targets.
   **Actor Eye-POV** puts the camera at the selected actor's eye for line-of-sight checks.
7. Paste a statement in **Narrative → Timeline** and press *Generate Timeline Events*: draft keyframes appear
   (yellow) for review; *Approve drafts* per actor.
8. Set incident date/time and GPS in the Case page and pick *Incident lighting* to orient the sun/moon.
9. **Export PDF Dossier…**: summary, perspective view, top-down floor plan, markers, measurements, actors,
   timeline log and the SHA-256 chain-of-custody table (hashes recomputed at export).

### Training mode (PRD §1.2)

In a TRAINING case the **Training** dock (tabbed with Properties) holds the instructor tools:

- **Hidden clues**: select a placard and *Hide selected marker as clue* (optional hint and points). Students
  never see it; each clue adds a "Find" criterion to the rubric.
- **Hypothesis branches**: the base timeline is shared; *New branch…* creates an alternative timeline (copied
  from the current one) and new keyframes go into the selected branch. A branch can be marked as the
  instructor's *reference solution*.
- **Rubric**: clue criteria (a student marker within 30 cm), *+ Selected measurement* (the student reproduces a
  reference ruler/trajectory within an endpoint tolerance) and *+ Manual* criteria scored by hand.
- **Export student package…** writes a new `.vcase` encrypted with a student passphrase. It holds the evidence,
  scene, visible markers and measurements, actors and non-reference branches, and the clue count and hints in
  the case description. Clues, the rubric, reference branches and the instructor's audit log are left out.
- The student opens the package; everything they place goes into their own **annotation layer**.
- **Import submission…** copies the student's layer back; pick the student to see the automatic grade,
  double-click manual criteria to score them, and their markers are overlaid in the viewport. The PDF dossier
  gets a *Training Assessment* section with every student's score.
- *Preview as student…* shows the case exactly as a student would see it.

Viewport: right-drag orbit/look, middle-drag pan, wheel zoom, `F` frame, WASD/QE in Free-Fly (Shift = fast),
`Space` play/pause, `,` / `.` step 0.1 s, `Esc` back to Select.

## Architecture

```
src/core/        DatabaseManager (SQLCipher, PRD schema + triggers), CryptoVault, CaseManager, IPCWorkerClient
src/viewport/    CollisionWorld (BVH ray casts), SceneLoader (Assimp), CameraController, LightingSystem,
                 ViewportWidget (OpenGL 3.3 renderer + HUD)
src/forensics/   ScaleCalibrator, EvidencePinTool, MeasurementTool, TrajectoryTool
src/simulation/  TimelineEngine, ActorManager, AnimationSystem (procedural rig + two-bone IK), NavMeshRouter
src/training/    TrainingManager (annotation layers, hypotheses, hidden clues, rubric, grading, student packages)
src/ui/          MainWindow, EvidenceDock, PropertiesDock, TimelineDock, TrainingDock, ReconstructionDialog, ReportExporter
worker/          worker_server.py (JSON-RPC 2.0 over stdio), photogrammetry.py, statement_parser.py
tests/           QtTest suites; worker/tests: pytest
```

The Python worker is started on demand (`$VERITAS_PYTHON` → bundled `worker/python/python.exe` → `python3`/`python`).
Photogrammetry engines are found on `PATH` or via `VERITAS_COLMAP`, `VERITAS_OPENMVS_DIR`, `VERITAS_MESHROOM`.
For LLM statement parsing set `VERITAS_LLM_MODEL` to a local GGUF file and install `llama-cpp-python`;
otherwise the deterministic rule-based parser is used.

### Chain-of-custody guarantees

- `case.vdb` is encrypted with the case passphrase (build fails if SQLCipher is missing unless explicitly overridden).
- `AuditLog` is append-only (UPDATE/DELETE blocked by triggers) and **hash-chained**: each entry stores
  `prev_hash`/`entry_hash`; the chain is verified on open and reported in the dossier.
- Evidence identity columns (hash, vault path, filename, ingest info) can never change; in FORENSIC mode
  evidence rows cannot be deleted and the case cannot be switched to TRAINING.
- Vault files are write-protected; tampering is detected by *Verify All Hashes* and in the report.

## PRD coverage (MVP)

| PRD item | Status |
|---|---|
| FR-01 case container, FR-02 hashing/vault, FR-03 annotations | Done |
| FR-04 photogrammetry pipeline + progress | Done (COLMAP+OpenMVS / Meshroom / COLMAP-only backends, floor alignment, collision mesh). **Not run end-to-end here**: no engine in the build container |
| FR-05 two-point scale calibration | Done (entities rescale with the scene) |
| FR-06 sun/moon lighting from date, time, GPS | Done (Meeus algorithms, tested against solstice/equinox and full/new moon) |
| FR-07 evidence pins, FR-08 ruler + trajectory cone | Done (origin-zone outline + area) |
| FR-09 actors, FR-10 timeline/keyframes/paths/IK, FR-11 Actor POV | Done (procedural mannequin, grid A* paths) |
| FR-12 narrative → timeline | Done (rule-based; optional local LLM) |
| FR-13 PDF dossier | Done |
| Training mode packaging (hidden clues, branching hypotheses, student layers, rubrics) | Done (student package export, submission import, auto + manual grading, PDF assessment) |
| Video thumbnails, RAW decoding, shadows | Not yet |

### Stack deviations from the PRD (deliberate for the MVP)

| PRD | MVP implementation | Why / swap path |
|---|---|---|
| OGRE-Next renderer | `ViewportWidget` (QOpenGLWidget, GL 3.3) | Builds anywhere with Qt only; rendering is isolated in one class |
| Jolt Physics ray casts | `CollisionWorld` (BVH + Möller–Trumbore, double precision) | Exact, deterministic, unit-tested; same "build from triangles / castRay → point+normal" interface |
| ozz-animation | `AnimationSystem` procedural rig + analytic two-bone IK | No rigged mannequin assets yet; joint set maps onto a rig |
| Recast/Detour | `NavMeshRouter` walkable grid + A* + string pulling | Single-storey scenes; swap in Detour behind `findPath` |
| QtPdf | `QPdfWriter` (QtGui) | QtPdf is a viewer; writing PDFs is QtGui's job |
