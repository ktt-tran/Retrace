"""FR-04 photogrammetry pipeline (local only).

Backends, tried in this order unless VERITAS_PHOTOGRAMMETRY forces one:
  1. "colmap_openmvs": COLMAP (SfM) + OpenMVS (densify, mesh, texture)  -> textured mesh
  2. "meshroom":       AliceVision meshroom_batch                          -> textured mesh
  3. "colmap":         COLMAP only (dense stereo + Poisson, needs CUDA)    -> untextured mesh

The resulting mesh is post-processed with trimesh: the dominant floor plane is
rotated to +Y, the floor moved to y=0 and the scene centred in XZ. A decimated
copy is written as the collision mesh. Outputs (PRD §5.1):
  <output_dir>/scene_textured.glb, <output_dir>/scene_collision.obj

Executables are found on PATH or through env vars VERITAS_COLMAP,
VERITAS_MESHROOM, VERITAS_OPENMVS_DIR.
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
from pathlib import Path
from typing import Callable

import numpy as np

Progress = Callable[[int, str], None]
QUALITY = {"DRAFT": 0, "STANDARD": 1, "FORENSIC_HIGH": 2, "FORENSIC HIGH": 2, "HIGH": 2}
MIN_IMAGES = 3
COLLISION_TARGET_FACES = {0: 20_000, 1: 60_000, 2: 150_000}


class PhotogrammetryError(Exception):
    def __init__(self, message: str, code: int = -32010, data=None):
        super().__init__(message)
        self.code, self.data = code, data


# ------------------------------------------------------------------ discovery

def _which(name: str, env: str | None = None) -> str | None:
    if env and os.environ.get(env):
        p = os.environ[env]
        return p if os.path.isfile(p) else None
    return shutil.which(name)


def _openmvs(tool: str) -> str | None:
    d = os.environ.get("VERITAS_OPENMVS_DIR")
    if d:
        for cand in (Path(d) / tool, Path(d) / f"{tool}.exe"):
            if cand.is_file():
                return str(cand)
    return shutil.which(tool)


def available_backends() -> list[str]:
    out = []
    colmap = _which("colmap", "VERITAS_COLMAP")
    if colmap and all(_openmvs(t) for t in ("InterfaceCOLMAP", "DensifyPointCloud", "ReconstructMesh", "TextureMesh")):
        out.append("colmap_openmvs")
    if _which("meshroom_batch", "VERITAS_MESHROOM"):
        out.append("meshroom")
    if colmap:
        out.append("colmap")
    return out


# ------------------------------------------------------------------ helpers

def _run(cmd: list[str], log, cwd: str | None = None) -> None:
    log("$ " + " ".join(cmd))
    proc = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if proc.returncode != 0:
        tail = "\n".join(proc.stdout.splitlines()[-20:])
        raise PhotogrammetryError(f"{Path(cmd[0]).name} failed (exit {proc.returncode})", data={"log_tail": tail})


def _stage_images(image_paths: list[str], work: Path) -> Path:
    img_dir = work / "images"
    img_dir.mkdir(parents=True, exist_ok=True)
    for i, p in enumerate(image_paths):
        src = Path(p)
        if not src.is_file():
            raise PhotogrammetryError(f"Image not found: {p}", code=-32602)
        # Copy, never modify the vault originals.
        shutil.copy2(src, img_dir / f"{i:04d}{src.suffix.lower()}")
    return img_dir


def _floor_align(mesh):
    """Rotate so the dominant large horizontal surface faces +Y, floor at y=0, centred in XZ."""
    import trimesh

    normals = mesh.face_normals
    areas = mesh.area_faces
    # Area-weighted clustering of normals on a coarse sphere grid.
    keys = np.round(normals * 4).astype(int)
    uniq, inv = np.unique(keys, axis=0, return_inverse=True)
    weights = np.bincount(inv.ravel(), weights=areas)
    best = int(np.argmax(weights))
    n = normals[inv.ravel() == best].T @ areas[inv.ravel() == best]
    n = n / (np.linalg.norm(n) + 1e-12)
    # Floor: most of the scene should lie on the positive side of the plane.
    centroid_side = (mesh.vertices - mesh.vertices.mean(0)) @ n
    if np.mean(centroid_side > 0) < 0.5:
        n = -n
    R = trimesh.geometry.align_vectors(n, [0.0, 1.0, 0.0])
    mesh.apply_transform(R)
    lo = np.percentile(mesh.vertices[:, 1], 1.0)
    c = mesh.bounds.mean(axis=0)
    mesh.apply_translation([-c[0], -lo, -c[2]])
    return mesh


def _decimate(mesh, target_faces: int):
    if len(mesh.faces) <= target_faces:
        return mesh.copy()
    try:
        return mesh.simplify_quadric_decimation(face_count=target_faces)
    except Exception:  # fast-simplification not installed
        return mesh.copy()


def _finalize(mesh_path: Path, out_dir: Path, quality: int, progress: Progress) -> dict:
    import trimesh

    progress(92, "MeshOptimization")
    loaded = trimesh.load(str(mesh_path), force="scene")
    mesh = loaded.to_geometry() if hasattr(loaded, "to_geometry") else loaded.dump(concatenate=True)
    mesh = _floor_align(mesh)
    visual = out_dir / "scene_textured.glb"
    collision = out_dir / "scene_collision.obj"
    mesh.export(str(visual))
    progress(96, "CollisionMesh")
    col = _decimate(mesh, COLLISION_TARGET_FACES[quality])
    col.visual = trimesh.visual.ColorVisuals()
    col.export(str(collision))
    progress(100, "Done")
    return {"visual_mesh_path": str(visual), "collision_mesh_path": str(collision), "polygon_count": int(len(mesh.faces))}


# ------------------------------------------------------------------ backends

def _colmap_sparse(colmap: str, img_dir: Path, work: Path, quality: int, progress: Progress, log) -> Path:
    db = work / "database.db"
    sparse = work / "sparse"
    sparse.mkdir(exist_ok=True)
    max_size = {0: 1600, 1: 3200, 2: 6400}[quality]
    progress(5, "FeatureExtraction")
    _run([colmap, "feature_extractor", "--database_path", str(db), "--image_path", str(img_dir),
          "--ImageReader.single_camera", "0", "--SiftExtraction.max_image_size", str(max_size)], log)
    progress(15, "FeatureMatching")
    _run([colmap, "exhaustive_matcher", "--database_path", str(db)], log)
    progress(25, "StructureFromMotion")
    _run([colmap, "mapper", "--database_path", str(db), "--image_path", str(img_dir), "--output_path", str(sparse)], log)
    model = sparse / "0"
    if not model.is_dir():
        raise PhotogrammetryError("Structure-from-motion failed: not enough overlap between photos")
    progress(35, "Undistortion")
    dense = work / "dense"
    _run([colmap, "image_undistorter", "--image_path", str(img_dir), "--input_path", str(model),
          "--output_path", str(dense), "--output_type", "COLMAP"], log)
    return dense


def _run_colmap_openmvs(img_dir: Path, work: Path, quality: int, progress: Progress, log) -> Path:
    colmap = _which("colmap", "VERITAS_COLMAP")
    dense = _colmap_sparse(colmap, img_dir, work, quality, progress, log)
    mvs = work / "mvs"
    mvs.mkdir(exist_ok=True)
    progress(40, "InterfaceCOLMAP")
    _run([_openmvs("InterfaceCOLMAP"), "-i", str(dense), "-o", str(mvs / "scene.mvs"), "--image-folder",
          str(dense / "images")], log, cwd=str(mvs))
    progress(45, "DepthMapEstimation")
    _run([_openmvs("DensifyPointCloud"), "scene.mvs", "--resolution-level", str({0: 2, 1: 1, 2: 0}[quality])],
         log, cwd=str(mvs))
    progress(70, "Meshing")
    _run([_openmvs("ReconstructMesh"), "scene_dense.mvs", "-p", "scene_dense.ply"], log, cwd=str(mvs))
    mesh_name = "scene_dense_mesh.ply"
    if quality >= 2 and _openmvs("RefineMesh"):
        progress(78, "MeshRefinement")
        _run([_openmvs("RefineMesh"), "scene_dense.mvs", "-m", mesh_name, "-o", "scene_dense_mesh_refine.mvs"],
             log, cwd=str(mvs))
        mesh_name = "scene_dense_mesh_refine.ply"
    progress(84, "Texturing")
    _run([_openmvs("TextureMesh"), "scene_dense.mvs", "-m", mesh_name, "-o", "scene_textured.mvs",
          "--export-type", "obj"], log, cwd=str(mvs))
    return mvs / "scene_textured.obj"


def _run_meshroom(img_dir: Path, work: Path, quality: int, progress: Progress, log) -> Path:
    exe = _which("meshroom_batch", "VERITAS_MESHROOM")
    out = work / "meshroom_out"
    progress(5, "Meshroom")
    _run([exe, "--input", str(img_dir), "--output", str(out), "--cache", str(work / "mr_cache")], log)
    progress(88, "Meshroom")
    for cand in out.rglob("texturedMesh.obj"):
        return cand
    raise PhotogrammetryError("Meshroom finished but produced no texturedMesh.obj")


def _run_colmap_only(img_dir: Path, work: Path, quality: int, progress: Progress, log) -> Path:
    colmap = _which("colmap", "VERITAS_COLMAP")
    dense = _colmap_sparse(colmap, img_dir, work, quality, progress, log)
    progress(45, "DepthMapEstimation")
    _run([colmap, "patch_match_stereo", "--workspace_path", str(dense)], log)
    progress(75, "Fusion")
    _run([colmap, "stereo_fusion", "--workspace_path", str(dense), "--output_path", str(dense / "fused.ply")], log)
    progress(85, "Meshing")
    _run([colmap, "poisson_mesher", "--input_path", str(dense / "fused.ply"), "--output_path",
          str(dense / "meshed-poisson.ply")], log)
    return dense / "meshed-poisson.ply"


BACKENDS = {"colmap_openmvs": _run_colmap_openmvs, "meshroom": _run_meshroom, "colmap": _run_colmap_only}


def reconstruct(image_paths: list[str], output_dir: str, quality: str = "STANDARD",
                progress: Progress = lambda p, s: None, log=print) -> dict:
    q = QUALITY.get(str(quality).upper().replace("-", "_"), 1)
    if len(image_paths) < MIN_IMAGES:
        raise PhotogrammetryError(f"At least {MIN_IMAGES} overlapping photos are required "
                                  f"(15-200 recommended); got {len(image_paths)}", code=-32602)
    forced = os.environ.get("VERITAS_PHOTOGRAMMETRY")
    backends = [forced] if forced else available_backends()
    if not backends or backends[0] not in BACKENDS:
        raise PhotogrammetryError(
            "No photogrammetry engine found. Install COLMAP + OpenMVS (recommended) or AliceVision Meshroom, "
            "then put them on PATH or set VERITAS_COLMAP / VERITAS_OPENMVS_DIR / VERITAS_MESHROOM.",
            code=-32010, data={"available": available_backends()})
    out = Path(output_dir)
    out.mkdir(parents=True, exist_ok=True)
    work = out / "_work"
    if work.exists():
        shutil.rmtree(work)
    progress(1, "StagingImages")
    img_dir = _stage_images(image_paths, work)
    mesh_path = BACKENDS[backends[0]](img_dir, work, q, progress, log)
    if not Path(mesh_path).is_file():
        raise PhotogrammetryError(f"Expected mesh not produced: {mesh_path}")
    result = _finalize(Path(mesh_path), out, q, progress)
    result["backend"] = backends[0]
    result["image_count"] = len(image_paths)
    (out / "reconstruction.json").write_text(json.dumps({**result, "quality": quality, "images": image_paths}, indent=2))
    return result


# ------------------------------------------------------------------ demo scene

def _box(extents, center, color):
    import trimesh

    m = trimesh.creation.box(extents=extents)
    m.apply_translation(center)
    mat = trimesh.visual.material.PBRMaterial(baseColorFactor=[*color, 255], metallicFactor=0.0, roughnessFactor=0.9)
    m.visual = trimesh.visual.TextureVisuals(material=mat)
    return m


def generate_demo_scene(output_dir: str, progress: Progress = lambda p, s: None) -> dict:
    """A 6 m x 8 m furnished room (metric, y-up, north = -Z) with a 203.2 cm doorway for calibration practice."""
    import trimesh

    progress(10, "BuildingDemoRoom")
    W, D, H, T = 6.0, 8.0, 2.7, 0.15  # width (x), depth (z), height, wall thickness
    wall = (214, 208, 196)
    parts = {
        "floor": _box([W, 0.05, D], [0, -0.025, 0], (120, 98, 78)),
        "ceiling": _box([W, 0.05, D], [0, H + 0.025, 0], (235, 235, 230)),
        "wall_south": _box([W, H, T], [0, H / 2, D / 2 + T / 2], wall),
        "wall_east": _box([T, H, D], [W / 2 + T / 2, H / 2, 0], wall),
        "wall_west_a": _box([T, H, 3.0], [-W / 2 - T / 2, H / 2, -2.5], wall),
        "wall_west_b": _box([T, H, 3.0], [-W / 2 - T / 2, H / 2, 2.5], wall),
        "wall_west_window_sill": _box([T, 0.9, 2.0], [-W / 2 - T / 2, 0.45, 0.0], wall),
        "wall_west_window_head": _box([T, 0.6, 2.0], [-W / 2 - T / 2, H - 0.3, 0.0], wall),
        # North wall with a 0.914 m x 2.032 m doorway centred at x = 1.5
        "wall_north_a": _box([W / 2 + 1.5 - 0.457, H, T], [(-W / 2 + 1.5 - 0.457) / 2, H / 2, -D / 2 - T / 2], wall),
        "wall_north_b": _box([W / 2 - 1.5 - 0.457, H, T], [(W / 2 + 1.5 + 0.457) / 2, H / 2, -D / 2 - T / 2], wall),
        "wall_north_header": _box([0.914, H - 2.032, T], [1.5, (H + 2.032) / 2, -D / 2 - T / 2], wall),
        "desk": _box([1.6, 0.75, 0.8], [2.0, 0.375, 1.0], (92, 64, 40)),
        "briefcase": _box([0.45, 0.12, 0.33], [2.1, 0.81, 1.05], (30, 30, 30)),
        "sofa_base": _box([2.2, 0.45, 0.9], [-1.6, 0.225, 2.9], (70, 90, 120)),
        "sofa_back": _box([2.2, 0.45, 0.2], [-1.6, 0.675, 3.25], (70, 90, 120)),
        "coffee_table": _box([1.1, 0.42, 0.6], [-1.6, 0.21, 1.6], (140, 110, 80)),
        "bookshelf": _box([1.2, 2.0, 0.35], [2.6, 1.0, -2.8], (110, 80, 55)),
        "rug": _box([2.4, 0.01, 1.6], [-1.6, 0.005, 1.8], (150, 40, 40)),
        "calibration_ruler": _box([1.0, 0.004, 0.04], [0.0, 0.002, -1.0], (250, 220, 40)),
    }
    scene = trimesh.Scene()
    for name, m in parts.items():
        scene.add_geometry(m, geom_name=name, node_name=name)
    out = Path(output_dir)
    out.mkdir(parents=True, exist_ok=True)
    progress(60, "Exporting")
    visual = out / "scene_textured.glb"
    collision = out / "scene_collision.obj"
    scene.export(str(visual))
    combined = trimesh.util.concatenate([m for k, m in parts.items() if k not in ("rug", "calibration_ruler")])
    combined.visual = trimesh.visual.ColorVisuals()
    combined.export(str(collision))
    landmarks = [
        {"name": "north door", "pos": [1.5, 0.0, -3.6]},
        {"name": "entryway", "pos": [1.5, 0.0, -3.0]},
        {"name": "desk", "pos": [2.0, 0.0, 0.25]},
        {"name": "briefcase", "pos": [2.1, 0.0, 0.3]},
        {"name": "sofa", "pos": [-1.6, 0.0, 2.2]},
        {"name": "coffee table", "pos": [-1.6, 0.0, 1.0]},
        {"name": "window", "pos": [-2.5, 0.0, 0.0]},
        {"name": "bookshelf", "pos": [2.4, 0.0, -2.2]},
        {"name": "center of room", "pos": [0.0, 0.0, 0.0]},
    ]
    (out / "landmarks.json").write_text(json.dumps(landmarks, indent=2))
    progress(100, "Done")
    return {
        "visual_mesh_path": str(visual),
        "collision_mesh_path": str(collision),
        "polygon_count": int(sum(len(m.faces) for m in parts.values())),
        "landmarks_path": str(out / "landmarks.json"),
        "backend": "demo",
    }
