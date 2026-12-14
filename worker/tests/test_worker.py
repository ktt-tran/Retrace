import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))

import photogrammetry  # noqa: E402
import statement_parser as sp  # noqa: E402

LANDMARKS = [
    {"name": "entryway", "pos": [1.2, 0.0, -3.4]},
    {"name": "coffee table", "pos": [0.0, 0.0, 0.5]},
    {"name": "north door", "pos": [0.0, 0.0, -4.0]},
    {"name": "desk", "pos": [2.0, 0.0, 1.0]},
]


def test_prd_example():
    res = sp.parse_narrative("Suspect A walked from the entryway to the coffee table at 00:05 and reached down.",
                             ["Suspect A"], LANDMARKS[:2])
    kfs = res["keyframes"]
    assert [(k["actor"], k["timestamp_sec"], k["pos"], k["action_state"]) for k in kfs] == [
        ("Suspect A", 0.0, [1.2, 0.0, -3.4], "WALK"),
        ("Suspect A", 5.0, [0.0, 0.0, 0.5], "REACH"),
    ]


def test_clock_times_and_pronouns():
    text = ("At 22:14, Suspect A entered through the north door, walked to the desk, and grabbed the briefcase. "
            "At 22:15 Victim 1 ran to the entryway. He then fell.")
    kfs = sp.parse_narrative(text, ["Suspect A", "Victim 1"], LANDMARKS)["keyframes"]
    a = [k for k in kfs if k["actor"] == "Suspect A"]
    v = [k for k in kfs if k["actor"] == "Victim 1"]
    assert a[0]["pos"] == [0.0, 0.0, -4.0] and a[0]["timestamp_sec"] == 0.0 and a[0]["action_state"] == "WALK"
    assert a[-1]["pos"] == [2.0, 0.0, 1.0] and a[-1]["action_state"] == "REACH"
    # walking 5.66 m at 1.4 m/s
    assert a[-1]["timestamp_sec"] == pytest.approx(4.0, abs=0.3)
    assert v[-1]["timestamp_sec"] == 60.0 and v[-1]["action_state"] == "FALL"


def test_relative_time_and_pm():
    text = "At 10:14 pm the suspect walked from the north door to the desk. 10 seconds later he crouched."
    kfs = sp.parse_narrative(text, ["Suspect A"], LANDMARKS)["keyframes"]
    assert kfs[-1]["action_state"] == "CROUCH"
    assert kfs[-1]["timestamp_sec"] == pytest.approx(kfs[-2]["timestamp_sec"] + 10, abs=0.11)


def test_empty_and_unknown():
    assert sp.parse_narrative("", ["A"], LANDMARKS)["keyframes"] == []
    res = sp.parse_narrative("Nothing happened here.", ["A"], LANDMARKS)
    assert res["keyframes"] == [] and res["warnings"]


def test_yaw_convention():
    assert sp.yaw_between([0, 0, 0], [0, 0, -1]) == pytest.approx(0)
    assert sp.yaw_between([0, 0, 0], [1, 0, 0]) == pytest.approx(90)


def test_reconstruct_requires_images(tmp_path):
    with pytest.raises(photogrammetry.PhotogrammetryError):
        photogrammetry.reconstruct([], str(tmp_path))


def test_reconstruct_without_engine(tmp_path, monkeypatch):
    monkeypatch.setattr(photogrammetry, "available_backends", lambda: [])
    monkeypatch.delenv("VERITAS_PHOTOGRAMMETRY", raising=False)
    imgs = []
    for i in range(3):
        p = tmp_path / f"{i}.jpg"
        p.write_bytes(b"x")
        imgs.append(str(p))
    with pytest.raises(photogrammetry.PhotogrammetryError) as e:
        photogrammetry.reconstruct(imgs, str(tmp_path / "out"))
    assert "No photogrammetry engine" in str(e.value)


def test_demo_scene_and_floor_align(tmp_path):
    import numpy as np
    import trimesh

    res = photogrammetry.generate_demo_scene(str(tmp_path))
    assert Path(res["visual_mesh_path"]).is_file() and Path(res["collision_mesh_path"]).is_file()
    col = trimesh.load(res["collision_mesh_path"], force="mesh")
    assert col.bounds[0][1] == pytest.approx(-0.05, abs=1e-6)
    # floor alignment recovers a tilted scene
    tilted = col.copy()
    tilted.apply_transform(trimesh.transformations.rotation_matrix(np.radians(30), [1, 0, 0]))
    aligned = photogrammetry._floor_align(tilted)
    up_area = aligned.area_faces[aligned.face_normals[:, 1] > 0.99].sum()
    assert up_area > 40  # floor (48 m^2) is horizontal again
    assert json.loads(Path(res["landmarks_path"]).read_text())[0]["name"] == "north door"


def _rpc(proc, msg):
    proc.stdin.write(json.dumps(msg) + "\n")
    proc.stdin.flush()
    while True:
        line = json.loads(proc.stdout.readline())
        if line.get("id") == msg["id"]:
            return line


def test_jsonrpc_server(tmp_path):
    proc = subprocess.Popen([sys.executable, "-u", str(HERE / "worker_server.py")], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, cwd=str(HERE))
    try:
        assert _rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "ping"})["result"]["pong"] is True
        assert _rpc(proc, {"jsonrpc": "2.0", "id": 2, "method": "nope"})["error"]["code"] == -32601
        r = _rpc(proc, {"jsonrpc": "2.0", "id": 3, "method": "generate_demo_scene", "params": {"output_dir": str(tmp_path)}})
        assert r["result"]["polygon_count"] > 100
        r = _rpc(proc, {"jsonrpc": "2.0", "id": 4, "method": "reconstruct_scene",
                        "params": {"image_paths": [], "output_dir": str(tmp_path)}})
        assert r["error"]["code"] == -32602
    finally:
        proc.stdin.close()
        proc.wait(timeout=5)


def test_detects_new_actors():
    res = sp.parse_narrative("Victim 1 sat on the desk. Suspect B ran from the north door to the desk.", [], LANDMARKS)
    assert res["actors_detected"] == ["Victim 1", "Suspect B"]
    assert {k["actor"] for k in res["keyframes"]} == {"Victim 1", "Suspect B"}


def test_story_order_and_elided_subject():
    lms = [{"name": "north door", "pos": [1.5, 0, -3.6]}, {"name": "desk", "pos": [2, 0, 0.25]},
           {"name": "sofa", "pos": [-1.6, 0, 2.2]}, {"name": "coffee table", "pos": [-1.6, 0, 1.0]}]
    text = ("At 22:14, Suspect A entered through the north door, walked to the desk, and grabbed the briefcase. "
            "Victim 1 was seated on the sofa. At 22:14:12 Suspect A walked to the coffee table and struck Victim 1. "
            "Victim 1 fell.")
    kfs = sp.parse_narrative(text, [], lms)["keyframes"]
    got = [(k["actor"], k["action_state"]) for k in kfs]
    assert ("Suspect A", "PUSH_STRIKE") in got  # "and struck Victim 1" keeps Suspect A as subject
    fall = next(k for k in kfs if k["action_state"] == "FALL")
    strike = next(k for k in kfs if k["action_state"] == "PUSH_STRIKE")
    assert fall["actor"] == "Victim 1" and fall["timestamp_sec"] >= strike["timestamp_sec"]
