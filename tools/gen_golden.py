"""Generates tests/golden/vision_golden.json using the Python reference Vision.

The C++ golden test replays the same cases against tests/fixtures/... and
compares score (+-1e-4), x, y, w, h and find_all ordering/overlap behaviour.

Run with the Python that can import the reference project (cv2/numpy bundled):

    python tools\\gen_golden.py
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
REF = Path(r"D:\project\hail-hydra")
FIX_IMG = REPO / "tests" / "fixtures" / "screenshots"
FIX_TPL = REPO / "tests" / "fixtures" / "templates"
OUT = REPO / "tests" / "golden" / "vision_golden.json"

sys.path.insert(0, str(REF))
import cv2  # noqa: E402
import numpy as np  # noqa: E402
from bot.vision import Vision  # noqa: E402

# (case id, image, template, region override or None, threshold override or None)
FIND_CASES = [
    ("menu_open_btn_evcap5_08", "evcap_5_08.png", "menu_open_btn", None, None),
    ("attack_btn_evcap5_08", "evcap_5_08.png", "attack_btn", None, None),
    ("popup_close_gray_evcap5_08", "evcap_5_08.png", "popup_close", None, None),
    ("quest_hud_guide_label_mask_now3", "now3.png", "quest_hud_guide_label", None, None),
    ("auto_label_on_white_text_now3", "now3.png", "auto_label_on", None, None),
    ("quest_track_on_live_step_6", "live_step_6.png", "quest_track_on", None, None),
    ("generic_back_arrow_live_step_6", "live_step_6.png", "generic_back_arrow", None, None),
    ("interact_pill_click_offset", "harvest_after_confirm.png", "interact_pill", None, None),
    # explicit threshold override (higher than score) -> no match
    ("menu_open_btn_override_too_high", "evcap_5_08.png", "menu_open_btn", None, 0.99999),
    # explicit region override -> still finds attack_btn
    ("attack_btn_explicit_region", "evcap_5_08.png", "attack_btn", [1000, 700, 1200, 900], None),
    # explicit threshold override lower than sidecar
    ("auto_label_on_override_low", "now3.png", "auto_label_on", None, 0.5),
]

FIND_ALL_CASES = [
    ("find_all_quest_track_on_live_step_6", "live_step_6.png", "quest_track_on", None, None, 20, 0.3),
    ("find_all_quest_track_on_limit3", "live_step_6.png", "quest_track_on", None, None, 3, 0.3),
    ("find_all_quest_hud_guide_label_mask", "now3.png", "quest_hud_guide_label", None, 0.9, 20, 0.3),
    ("find_all_popup_close_gray_evcap5_08", "evcap_5_08.png", "popup_close", None, 0.5, 20, 0.3),
    ("find_all_interact_pill_overlap08", "harvest_after_confirm.png", "interact_pill", None, 0.3, 20, 0.8),
]


def load_image(name: str):
    data = np.fromfile(str(FIX_IMG / name), dtype=np.uint8)
    return cv2.imdecode(data, cv2.IMREAD_COLOR)


def match_dict(m):
    if m is None:
        return None
    return {"name": m.name, "score": round(float(m.score), 6), "x": m.x, "y": m.y, "w": m.w, "h": m.h}


def main() -> int:
    vision = Vision(FIX_TPL, 0.82)
    out = {
        "meta": {
            "generated_by": "tools/gen_golden.py",
            "reference_cv2": cv2.__version__,
            "global_threshold": 0.82,
            "score_tolerance": 2e-4,
        },
        "templates": {},
        "find_cases": [],
        "find_all_cases": [],
    }
    for tpl_file in sorted(FIX_TPL.glob("*.png")):
        name = tpl_file.stem
        info = vision._load(name)
        out["templates"][name] = {
            "w": info["w"],
            "h": info["h"],
            "mode": info["mode"],
            "gray": bool(info["gray"]),
            "has_mask": info["mask"] is not None,
            "has_alpha": bool(info["has_alpha"]),
            "threshold": info["threshold"],
            "region": list(info["region"]) if info["region"] is not None else None,
            "click_offset": list(info["click_offset"]) if info["click_offset"] is not None else None,
            "mask_min": info["mask_min"],
            "mask_spread": info["mask_spread"],
            "threshold_for": vision.threshold_for(name),
        }

    for cid, img_name, tpl, region, thr in FIND_CASES:
        img = load_image(img_name)
        r = tuple(region) if region is not None else None
        m = vision.find(img, tpl, threshold=thr, region=r)
        out["find_cases"].append(
            {
                "id": cid,
                "image": img_name,
                "template": tpl,
                "region": region,
                "threshold": thr,
                "expected": match_dict(m),
            }
        )

    for cid, img_name, tpl, region, thr, limit, overlap in FIND_ALL_CASES:
        img = load_image(img_name)
        r = tuple(region) if region is not None else None
        ms = vision.find_all(img, tpl, threshold=thr, region=r, limit=limit, overlap=overlap)
        out["find_all_cases"].append(
            {
                "id": cid,
                "image": img_name,
                "template": tpl,
                "region": region,
                "threshold": thr,
                "limit": limit,
                "overlap": overlap,
                "expected": [match_dict(m) for m in ms],
            }
        )

    OUT.write_text(json.dumps(out, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(out['find_cases'])} find, {len(out['find_all_cases'])} find_all cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
