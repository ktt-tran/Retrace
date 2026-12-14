"""FR-12 Text-to-Timeline parser.

Turns a witness statement or case narrative into DRAFT keyframes for the
investigator to review. Two backends:

* Local LLM (llama-cpp-python) when installed and VERITAS_LLM_MODEL points at a
  GGUF model file. Output is validated against the same schema as below.
* Deterministic rule-based parser (always available, used as fallback). It
  understands times ("at 22:14", "at 00:05", "10:14 pm", "3 seconds later"),
  movement verbs with origins/destinations ("walked from the entryway to the
  desk"), and the PRD's action library.

Time conventions for the rule-based parser:
  * "00:SS" / "0:SS" or "MM:SS" with an explicit "seconds"/"timeline" context is
    timeline time (minutes:seconds).
  * "HH:MM", "HH:MM:SS" or any time with am/pm is wall-clock time. The first
    clock time in the narrative becomes timeline 0, later ones are relative.
  * A time written before the verb marks when the action starts; a time written
    after the destination marks arrival.
"""
from __future__ import annotations

import json
import math
import os
import re
from dataclasses import dataclass, field

WALK_SPEED = 1.4  # m/s
RUN_SPEED = 3.5

ACTION_STATES = ["IDLE", "WALK", "RUN", "CROUCH", "REACH", "POINT_AIM", "PUSH_STRIKE", "FALL", "SUPINE", "SEATED"]

# verb stem -> (action, is_movement)
VERBS: list[tuple[str, str, bool]] = [
    (r"ran|run(?:s|ning)?|rush(?:ed|es)?|sprint(?:ed|s)?|fled|flee(?:s)?|chas(?:ed|es)|dash(?:ed|es)?", "RUN", True),
    (r"walk(?:ed|s|ing)?|went|go(?:es)?|mov(?:ed|es)|enter(?:ed|s)?|exit(?:ed|s)?|left|approach(?:ed|es)?|"
     r"head(?:ed|s)?|stepp?(?:ed|s)?|came|com(?:es|ing)|return(?:ed|s)?|proceed(?:ed|s)?|crossed|backed", "WALK", True),
    (r"crouch(?:ed|es)?|kn(?:elt|eeled|eels)|squat(?:ted|s)?|duck(?:ed|s)?|bent down|bend(?:s)? down", "CROUCH", False),
    (r"reach(?:ed|es)?|grab(?:bed|s)?|pick(?:ed|s)? up|took|tak(?:es|ing)|seiz(?:ed|es)|snatch(?:ed|es)?|"
     r"lift(?:ed|s)?", "REACH", False),
    (r"point(?:ed|s)?|aim(?:ed|s)?|rais(?:ed|es) (?:the|a|his|her|their) (?:gun|weapon|pistol|firearm|knife)|"
     r"brandish(?:ed|es)?|fir(?:ed|es)|shot|shoots", "POINT_AIM", False),
    (r"push(?:ed|es)?|shov(?:ed|es)|str(?:uck|ikes)|hit(?:s)?|punch(?:ed|es)?|stabb?(?:ed|s)|kick(?:ed|s)?|"
     r"slapp?(?:ed|s)|attack(?:ed|s)?|swung", "PUSH_STRIKE", False),
    (r"fell|fall(?:s)?|collaps(?:ed|es)|dropp?(?:ed|s) to the (?:floor|ground)|slump(?:ed|s)?", "FALL", False),
    (r"lay|lying|lies|lain", "SUPINE", False),
    (r"sat|sit(?:s)?|seated", "SEATED", False),
    (r"stood|stand(?:s)?|wait(?:ed|s)?|paus(?:ed|es)|stopp?(?:ed|s)|remain(?:ed|s)?|stay(?:ed|s)?|"
     r"turn(?:ed|s)?", "IDLE", False),
]
VERB_RE = re.compile(r"\b(" + "|".join(f"(?:{v[0]})" for v in VERBS) + r")\b", re.I)

CLOCK_RE = re.compile(
    r"\b(?:at\s+|around\s+|approximately\s+|about\s+|by\s+)?"
    r"(?P<h>\d{1,2}):(?P<m>\d{2})(?::(?P<s>\d{2}(?:\.\d+)?))?\s*(?P<ampm>[ap]\.?m\.?)?\b",
    re.I,
)
RELATIVE_RE = re.compile(
    r"\b(?:(?P<n>\d+(?:\.\d+)?|a few|several|a couple of|one|two|three|four|five|ten|thirty)\s+"
    r"(?P<unit>seconds?|secs?|minutes?|mins?))\s+(?:later|after(?:wards)?)\b|\bafter\s+"
    r"(?P<n2>\d+(?:\.\d+)?|a few|several|one|two|three|four|five|ten|thirty)\s+(?P<unit2>seconds?|secs?|minutes?|mins?)\b",
    re.I,
)
WORD_NUM = {"a few": 3, "several": 5, "a couple of": 2, "one": 1, "two": 2, "three": 3, "four": 4, "five": 5,
            "ten": 10, "thirty": 30}
PRONOUNS = re.compile(r"\b(he|she|they|him|her|them)\b", re.I)


class ParseError(Exception):
    pass


@dataclass
class Keyframe:
    actor: str
    timestamp_sec: float
    pos: list[float]
    action_state: str
    yaw_deg: float | None = None
    source_text: str = ""
    confidence: float = 0.8

    def to_json(self) -> dict:
        d = {
            "actor": self.actor,
            "timestamp_sec": round(self.timestamp_sec, 1),
            "pos": [round(float(c), 4) for c in self.pos],
            "action_state": self.action_state,
            "source_text": self.source_text,
            "confidence": round(self.confidence, 2),
        }
        if self.yaw_deg is not None:
            d["yaw_deg"] = round(self.yaw_deg, 1)
        return d


@dataclass
class _ActorState:
    pos: list[float] | None = None
    time: float = 0.0
    keyframes: list[Keyframe] = field(default_factory=list)


def yaw_between(a, b) -> float:
    """Yaw convention shared with the C++ engine: 0 = -Z, 90 = +X."""
    dx, dz = b[0] - a[0], b[2] - a[2]
    return (math.degrees(math.atan2(dx, -dz)) + 360.0) % 360.0


def _dist(a, b) -> float:
    return math.dist(a, b)


def _norm(s: str) -> str:
    return re.sub(r"\s+", " ", s.lower()).strip()


def _find_landmark(text: str, landmarks: list[dict]) -> tuple[dict | None, int]:
    """Best landmark mentioned in `text`: longest exact name, then all-words match. Returns (landmark, position)."""
    t = _norm(text)
    best, best_len, best_pos = None, 0, -1
    for lm in landmarks:
        name = _norm(lm["name"])
        m = re.search(r"\b" + re.escape(name) + r"\b", t)
        if m and len(name) > best_len:
            best, best_len, best_pos = lm, len(name), m.start()
    if best:
        return best, best_pos
    for lm in landmarks:  # e.g. landmark "north door" vs text "door on the north side"
        words = [w for w in _norm(lm["name"]).split() if len(w) > 2]
        if words and all(re.search(r"\b" + re.escape(w) + r"\b", t) for w in words):
            return lm, t.find(words[-1])
    return None, -1


VERB_ALT = "(?:" + "|".join(f"(?:{v[0]})" for v in VERBS) + ")"
_SPLIT_RE = re.compile(
    r"(?:,\s*(?:and\s+then\s+|and\s+|then\s+)?|\s+(?:and\s+then|then|and|before|after\s+which)\s+)"
    r"(?=(?:(?:he|she|they|it|\w+)\s+){0,2}?(?:" + r"\b" + VERB_ALT + r"\b))",
    re.I,
)


def _split_clauses(text: str) -> list[str]:
    sentences = re.split(r"(?<=[.!?;])\s+|\n+", text.strip())
    clauses: list[str] = []
    for s in sentences:
        pending = ""
        for part in _SPLIT_RE.split(s):
            part = part.strip(" ,.")
            if not part:
                continue
            if not VERB_RE.search(part):  # e.g. "At 22:14" or "He": attach to the next clause
                pending = f"{pending} {part}".strip()
                continue
            clauses.append(f"{pending} {part}".strip() if pending else part)
            pending = ""
        if pending and clauses:
            clauses[-1] = f"{clauses[-1]} {pending}"
    return clauses


class _Clock:
    def __init__(self, start: float):
        self.origin_clock: float | None = None
        self.start = start

    def parse(self, m: re.Match) -> float:
        h, mi = int(m.group("h")), int(m.group("m"))
        s = float(m.group("s") or 0)
        ampm = (m.group("ampm") or "").lower().replace(".", "")
        is_timeline = h == 0 and not ampm and m.group("s") is None
        if is_timeline:
            return self.start + h * 60 + mi  # "00:05" -> 5 s (MM:SS)
        if ampm == "pm" and h < 12:
            h += 12
        if ampm == "am" and h == 12:
            h = 0
        clock = h * 3600 + mi * 60 + s
        if self.origin_clock is None:
            self.origin_clock = clock
        delta = clock - self.origin_clock
        if delta < -12 * 3600:  # crossed midnight
            delta += 24 * 3600
        return self.start + delta


def _relative_seconds(m: re.Match) -> float:
    n = m.group("n") or m.group("n2")
    unit = (m.group("unit") or m.group("unit2")).lower()
    val = WORD_NUM.get(n.lower(), None) if not re.match(r"\d", n) else float(n)
    val = float(val if val is not None else 1)
    return val * (60 if unit.startswith("min") else 1)


def _match_actor(clause: str, actors: list[str], last: str | None, verb_pos: int) -> tuple[str | None, float]:
    """The clause's subject: an actor (or role word) mentioned BEFORE the verb; otherwise the previous subject
    (pronouns and elided subjects such as "... and struck Victim 1")."""
    low = clause.lower()
    best, best_pos = None, 10**9
    for a in actors:
        m = re.search(r"\b" + re.escape(a.lower()) + r"\b", low)
        if m and m.start() < verb_pos and m.start() < best_pos:
            best, best_pos = a, m.start()
    if best:
        return best, 1.0
    for role in ("suspect", "victim", "witness", "officer"):
        m = re.search(r"\b" + role + r"\b", low)
        if m and m.start() < verb_pos:
            cands = [a for a in actors if role in a.lower()]
            if len(cands) == 1:
                return cands[0], 0.8
    if last:
        return last, 0.7
    return (actors[0], 0.4) if actors else (None, 0.0)


def parse_rule_based(text: str, actors: list[str], landmarks: list[dict], start_time_sec: float = 0.0) -> list[Keyframe]:
    landmarks = [lm for lm in landmarks if lm.get("name") and isinstance(lm.get("pos"), (list, tuple))]
    clock = _Clock(start_time_sec)
    states: dict[str, _ActorState] = {}
    out: list[Keyframe] = []
    last_actor: str | None = None
    global_time = start_time_sec

    def add(kf: Keyframe) -> None:
        st = states[kf.actor]
        prev = st.keyframes[-1] if st.keyframes else None
        if prev and abs(prev.timestamp_sec - kf.timestamp_sec) < 0.05 and _dist(prev.pos, kf.pos) < 0.05:
            # Same instant & place: the newer action replaces an IDLE/locomotion arrival state.
            if prev.action_state in ("IDLE",) or kf.action_state not in ("IDLE",):
                prev.action_state = kf.action_state
                prev.source_text = (prev.source_text + " | " + kf.source_text).strip(" |")
                prev.confidence = min(prev.confidence, kf.confidence)
            return
        st.keyframes.append(kf)
        out.append(kf)

    for clause in _split_clauses(text):
        verb_m = VERB_RE.search(clause)
        if not verb_m:
            continue
        verb = verb_m.group(1)
        action, moving = next((a, mv) for pat, a, mv in VERBS if re.fullmatch(pat, verb, re.I))
        actor, conf = _match_actor(clause, actors, last_actor, verb_m.start())
        if actor is None:
            continue
        last_actor = actor
        st = states.setdefault(actor, _ActorState(time=global_time))
        # Story order: an untimed clause happens no earlier than the latest event told so far.
        st.time = max(st.time, global_time)

        # Times
        explicit_start = explicit_end = None
        for m in CLOCK_RE.finditer(clause):
            t = clock.parse(m)
            if m.start() < verb_m.start():
                explicit_start = t
            else:
                explicit_end = t
        rel = RELATIVE_RE.search(clause)
        if rel and explicit_start is None:
            explicit_start = st.time + _relative_seconds(rel)

        tail = clause[verb_m.end():]
        if moving:
            origin = dest = None
            fm = re.search(r"\bfrom\b(.*?)(?:\bto\b|\btoward(?:s)?\b|\binto\b|$)", tail, re.I)
            if fm:
                origin, _ = _find_landmark(fm.group(1), landmarks)
            dm = re.search(r"\b(?:to|toward(?:s)?|into|onto|towards|through|out of|past|over to|up to|in(?:side)?)\b(.*)$",
                           tail[fm.end(1):] if fm else tail, re.I)
            if dm:
                dest, _ = _find_landmark(dm.group(1), landmarks)
            if dest is None and origin is None:
                dest, _ = _find_landmark(tail, landmarks)
            start_pos = origin["pos"] if origin else st.pos
            entering = re.match(r"enter|came|com", verb, re.I) is not None
            if start_pos is None and dest is not None and entering:
                # "entered through the north door": appears at the door.
                start_pos, dest = dest["pos"], None
            t0 = explicit_start if explicit_start is not None else st.time
            if start_pos is not None:
                kf_action = action
                yaw = yaw_between(start_pos, dest["pos"]) if dest else None
                add(Keyframe(actor, t0, list(start_pos), kf_action if dest else "IDLE", yaw, clause, conf * (1.0 if origin or st.pos else 0.7)))
                st.pos = list(start_pos)
            if dest is not None:
                p0 = st.pos if st.pos is not None else dest["pos"]
                d = _dist(p0, dest["pos"])
                speed = RUN_SPEED if action == "RUN" else WALK_SPEED
                t1 = explicit_end if explicit_end is not None and explicit_end > t0 else t0 + max(0.5, d / speed)
                if st.pos is None:  # destination known but origin unknown: place there
                    t1 = t0
                yaw = yaw_between(p0, dest["pos"]) if d > 1e-6 else None
                add(Keyframe(actor, t1, list(dest["pos"]), "IDLE", yaw, clause, conf))
                st.pos, st.time = list(dest["pos"]), t1
            else:
                st.time = t0
        else:
            t0 = explicit_start if explicit_start is not None else (explicit_end if explicit_end is not None else st.time)
            lm, _ = _find_landmark(tail, landmarks)
            pos = st.pos
            if pos is None and lm is not None:
                pos = lm["pos"]
            if pos is None:
                continue  # no spatial anchor; cannot place
            yaw = None
            if lm is not None and st.pos is not None and _dist(st.pos, lm["pos"]) > 0.3:
                yaw = yaw_between(st.pos, lm["pos"])  # face the thing being reached/pointed at
            add(Keyframe(actor, t0, list(pos), action, yaw, clause, conf))
            st.pos = list(pos)
            st.time = t0 + (1.0 if action == "FALL" else 0.0)
        global_time = max(global_time, st.time)

    out.sort(key=lambda k: (k.timestamp_sec, k.actor))
    return out


# --------------------------- LLM backend ---------------------------

def llm_available() -> bool:
    path = os.environ.get("VERITAS_LLM_MODEL", "")
    if not path or not os.path.isfile(path):
        return False
    try:
        import llama_cpp  # noqa: F401
    except ImportError:
        return False
    return True


_LLM = None

PROMPT = """You convert police witness statements into simulation keyframes.
Return ONLY JSON: {{"keyframes":[{{"actor":str,"timestamp_sec":number,"landmark":str,"action_state":str}}]}}
actor must be one of: {actors}
landmark must be one of: {landmarks}
action_state must be one of: {actions}
Timeline starts at {start} seconds. "00:05" means 5 seconds into the timeline; the first wall-clock time is time 0.
Statement:
\"\"\"{text}\"\"\"
"""


def parse_llm(text: str, actors: list[str], landmarks: list[dict], start_time_sec: float = 0.0) -> list[Keyframe]:
    global _LLM
    from llama_cpp import Llama

    if _LLM is None:
        _LLM = Llama(model_path=os.environ["VERITAS_LLM_MODEL"], n_ctx=4096, verbose=False)
    prompt = PROMPT.format(actors=json.dumps(actors), landmarks=json.dumps([lm["name"] for lm in landmarks]),
                           actions=json.dumps(ACTION_STATES), start=start_time_sec, text=text)
    resp = _LLM.create_chat_completion(messages=[{"role": "user", "content": prompt}], temperature=0.0,
                                       response_format={"type": "json_object"})
    data = json.loads(resp["choices"][0]["message"]["content"])
    by_name = {_norm(lm["name"]): lm for lm in landmarks}
    out = []
    for k in data.get("keyframes", []):
        lm = by_name.get(_norm(str(k.get("landmark", ""))))
        actor = k.get("actor")
        action = str(k.get("action_state", "IDLE")).upper()
        if lm is None or actor not in actors or action not in ACTION_STATES:
            continue
        out.append(Keyframe(actor, float(k.get("timestamp_sec", start_time_sec)), list(lm["pos"]), action,
                            None, "LLM", 0.6))
    return out


ACTOR_NAME_RE = re.compile(r"\b((?:Suspect|Victim|Witness|Officer|Detective|Det\.|Ofc\.)\s+(?:[A-Z]\w*|\d+))\b")


def detect_actors(text: str) -> list[str]:
    """Role-labelled names such as "Suspect A", "Victim 1", "Officer Diaz" in order of first mention."""
    seen: list[str] = []
    for m in ACTOR_NAME_RE.finditer(text):
        name = m.group(1)
        if name not in seen:
            seen.append(name)
    return seen


def parse_narrative(text: str, actors: list[str], landmarks: list[dict], start_time_sec: float = 0.0) -> dict:
    if not text.strip():
        return {"keyframes": [], "backend": "none", "warnings": ["Empty narrative"], "actors_detected": []}
    warnings: list[str] = []
    detected = [a for a in detect_actors(text) if a not in actors]
    actors = list(actors) + detected
    backend = "rules"
    kfs: list[Keyframe] = []
    if llm_available():
        try:
            kfs = parse_llm(text, actors, landmarks, start_time_sec)
            backend = "llm"
        except Exception as e:  # noqa: BLE001
            warnings.append(f"LLM parse failed, used rule-based parser: {e}")
    if not kfs:
        kfs = parse_rule_based(text, actors, landmarks, start_time_sec)
        backend = "rules"
    if not landmarks:
        warnings.append("No landmarks supplied; only clauses naming earlier positions could be placed.")
    if not kfs:
        warnings.append("No actions with a known actor and location were found.")
    used = {k.actor for k in kfs}
    return {"keyframes": [k.to_json() for k in kfs], "backend": backend, "warnings": warnings,
            "actors_detected": [a for a in detected if a in used]}
