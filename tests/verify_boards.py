"""用第三方软件识别程序生成的标定板, 并与理论坐标比较.

用法:
  1. 设环境变量 ALIGNSIM_BOARD_DUMP=<目录>, 运行 test_board dumpForExternalCheck
  2. python tests/verify_boards.py <目录>
依赖: opencv-python, numpy; 可选 mvtec-halcon (Halcon 板与 DM 码), pymupdf (PDF), zxing-cpp (DM 码), aprilgrid (Kalibr 板)
没装的可选库会跳过对应检查并在结果里写明. 每块板测 3 张图: 正对原图 / 透视+模糊+噪声 / PDF 栅格化.
"""
import json
import re
import sys
from pathlib import Path

import cv2
import numpy as np

try:
    import halcon as ha
except Exception:
    ha = None
try:
    import pymupdf
except Exception:
    pymupdf = None
try:
    import aprilgrid
except Exception:
    aprilgrid = None
try:
    import zxingcpp
except Exception:
    zxingcpp = None

DIR = Path(sys.argv[1])
A = cv2.aruco


def apply_h(H, pts):
    return cv2.perspectiveTransform(np.asarray(pts, float).reshape(-1, 1, 2), H).reshape(-1, 2)


def views(b):
    """(名称, 图像, 格坐标→图像像素中心坐标的单应)"""
    p = b["px"]
    raw = cv2.imdecode(np.fromfile(DIR / (b["name"] + ".png"), np.uint8), cv2.IMREAD_GRAYSCALE)
    H = np.array([[p, 0, -0.5], [0, p, -0.5], [0, 0, 1.0]])  # 像素边界坐标 → 像素中心坐标
    yield "原图", raw, H
    h, w = raw.shape
    s = 1.0 if b["codes"] else min(1.0, 2400 / max(h, w))  # DM 码模块缩小后不足 3 像素, 任何软件都读不稳
    src = np.float32([[0, 0], [w, 0], [w, h], [0, h]])
    dst = np.float32([[.07 * w, .05 * h], [.97 * w, .02 * h], [.93 * w, .96 * h], [.02 * w, .93 * h]]) * s
    P = cv2.getPerspectiveTransform(src, dst)
    warp = cv2.warpPerspective(raw, P, (int(w * s), int(h * s)), flags=cv2.INTER_AREA, borderValue=255)
    img = cv2.GaussianBlur(warp, (0, 0), 0.8).astype(float) * 0.7 + 30
    img += np.random.default_rng(1).normal(0, 2, img.shape)
    yield "透视", np.clip(img, 0, 255).astype(np.uint8), P @ H
    if pymupdf:
        page = pymupdf.open(DIR / (b["name"] + ".pdf"))[0]
        mm = 2.0  # 导出时的打印格距
        want = ((np.array([w, h]) / p) * mm)
        got = np.array([page.rect.width, page.rect.height]) / 72 * 25.4
        assert np.abs(got - want).max() < 0.2, f"PDF 页面 {got} mm, 应为 {want} mm"
        dpi = min(600, p / mm * 25.4)
        pix = page.get_pixmap(dpi=int(dpi), colorspace=pymupdf.csGRAY)
        img = np.frombuffer(pix.samples, np.uint8).reshape(pix.h, pix.stride)[:, :pix.w].copy()
        k = mm / 25.4 * int(dpi)
        yield "PDF", img, np.array([[k, 0, -0.5], [0, k, -0.5], [0, 0, 1.0]])


def err(found, H, ideal):
    return float(np.linalg.norm(np.asarray(found, float).reshape(-1, 2) - apply_h(H, ideal), axis=1).max())


def ha_img(img):
    return ha.himage_from_numpy_array(np.ascontiguousarray(img))


def check_dm(b, img, H):
    """每个码: 内容里的坐标必须与码中心所在角点一致"""
    m, ox, oy, out = b["margin"], b["cols"] // 2, b["rows"] // 2, []
    Hi = np.linalg.inv(H)

    def judge(items, who):
        bad = 0
        for text, c in items:
            g = re.fullmatch(r"(-?\d+),(-?\d+) V1 P2 MM", text)
            if not g:
                bad += 1
                continue
            q = apply_h(Hi, [c])[0]
            bad += np.abs(q - [int(g[1]) + ox + m, int(g[2]) + oy + m]).max() > 0.1
        out.append(f"{who} {len(items)}/{b['codes']} 码, 坐标不符 {bad}")
        return bad == 0 and len(set(t for t, _ in items)) == b["codes"]

    ok = True
    if ha:
        h = ha.create_data_code_2d_model("Data Matrix ECC 200", ["default_parameters", "polarity"], ["enhanced_recognition", "light_on_dark"])
        xld, res, texts = ha.find_data_code_2d(ha_img(img), h, "stop_after_result_num", 1000)
        _, r, c, _ = ha.area_center_xld(xld)
        ok &= judge([(t, (x, y)) for t, x, y in zip(texts, c, r)], "Halcon")
        if texts:
            mir = ha.get_data_code_2d_results(h, res[0], "mirrored")
            out.append(f"镜像={mir[0]}")
            ok &= mir[0] == "yes"
    if zxingcpp:
        zs = zxingcpp.read_barcodes(img, formats=zxingcpp.BarcodeFormat.DataMatrix)
        pts = [(z.text, np.mean([[q.x, q.y] for q in (z.position.top_left, z.position.top_right, z.position.bottom_right, z.position.bottom_left)], 0)) for z in zs]
        judge(pts, "zxing")  # 供参考: zxing 单图最多返回 255 个且不保证全读
    # 角点: 亚像素鞍点与理论位置比较 (避开码区)
    pts = np.array(b["features"])
    X, Y = pts[:, 0] - m - ox, pts[:, 1] - m - oy
    free = np.ones(len(pts), bool)
    for x in range(-ox, ox + 1):
        for y in range(-oy, oy + 1):
            if (x % 10 == 0 and y % 10 == 0) or (x % 10 == 5 and y % 10 == 5):
                free &= ~((np.abs(X - x) <= 1) & (np.abs(Y - y) <= 1))
    q = apply_h(H, pts[free]).astype(np.float32).reshape(-1, 1, 2)
    e = err(cv2.cornerSubPix(img, q + 0.7, (5, 5), (-1, -1), (3, 60, 1e-3)), H, pts[free])
    out.append(f"角点误差 {e:.3f}px")
    return ok and e < 0.3, ", ".join(out)


def check_caltab(b, img, H):
    if not ha:
        return None, "未装 Halcon"
    d = 0.01
    f = str(DIR / "tmp.descr")
    ha.gen_caltab(b["cols"], b["rows"], d, b["circleRatio"], f, str(DIR / "tmp.ps"))
    im = ha_img(img)
    reg = ha.find_caltab(im, f, 3, 112, 5)
    h, w = img.shape
    cam = ["area_scan_division", 0.05, 0, 5e-6, 5e-6, w / 2, h / 2, w, h]
    r, c, _ = ha.find_marks_and_pose(im, reg, f, cam, 128, 10, 18, 0.7, 5, 5000)
    e = err(np.c_[c, r], H, b["features"])
    return len(r) == b["cols"] * b["rows"] and e < 0.4, f"find_caltab + find_marks_and_pose {len(r)} 点, 误差 {e:.3f}px"


def check_hex(b, img, H):
    if not ha:
        return None, "未装 Halcon"
    f = str(DIR / "tmp.cpd")
    dia = 0.005
    ha.create_caltab(b["rows"], b["cols"], dia, [q[1] for q in b["finders"]], [q[0] for q in b["finders"]],
                     "dark_on_light" if b["invert"] else "light_on_dark", f, str(DIR / "tmp.ps"))
    h, w = img.shape
    cam = ["area_scan_division", 0.05, 0, 5e-6, 5e-6, w / 2, h / 2, w, h]
    cd = ha.create_calib_data("calibration_object", 1, 1)
    ha.set_calib_data_cam_param(cd, 0, [], cam)
    ha.set_calib_data_calib_object(cd, 0, f)
    ha.find_calib_object(ha_img(img), cd, 0, 0, 0, [], [])
    r, c, idx, _ = ha.get_calib_data_observ_points(cd, 0, 0, 0)
    e = err(np.c_[c, r], H, np.array(b["features"])[np.array(idx, int)])
    n = b["cols"] * b["rows"]
    return len(r) > 0.95 * n and e < 0.4, f"find_calib_object {len(r)}/{n} 点, 误差 {e:.3f}px"


def aruco_params():
    q = A.DetectorParameters()
    q.cornerRefinementMethod = A.CORNER_REFINE_SUBPIX
    return q


def check_charuco(b, img, H):
    d = A.getPredefinedDictionary(getattr(A, b["dict"]))
    n = b["cols"] * b["rows"] // 2
    ids = np.arange(b["firstId"], b["firstId"] + n)
    bd = A.CharucoBoard((b["cols"], b["rows"]), 1.0, b["markerRatio"], d, ids)
    bd.setLegacyPattern(b["legacy"])
    corners, cid, _, mid = A.CharucoDetector(bd).detectBoard(img)
    e = err(corners, H, np.array(b["features"])[cid.ravel()])
    want = (b["cols"] - 1) * (b["rows"] - 1)
    return len(cid) == want and len(mid) == n and e < 0.4, f"CharucoDetector 角点 {len(cid)}/{want}, 标记 {len(mid)}/{n}, 误差 {e:.3f}px"


def check_aprilgrid(b, img, H):
    """aprilgrid 库专门识别 Kalibr 板 (2 模块黑边): 角序左下起逆时针, 编号从左下角起"""
    if not aprilgrid:
        return None, "未装 aprilgrid"
    tags = aprilgrid.Detector("t36h11").detect(img)
    n, F, worst = b["cols"] * b["rows"], np.array(b["features"]).reshape(-1, 4, 2), 0.0
    for t in tags:
        r, c = divmod(t.tag_id, b["cols"])
        worst = max(worst, err(t.corners, H, F[(b["rows"] - 1 - r) * b["cols"] + c][[3, 2, 1, 0]]))
    return len({t.tag_id for t in tags}) == n and worst < 0.5, f"aprilgrid {len(tags)}/{n}, 编号与位置一致, 误差 {worst:.3f}px"


def check_aruco(b, img, H):
    name = b["dict"]
    corners, ids, _ = A.ArucoDetector(A.getPredefinedDictionary(getattr(A, name)), aruco_params()).detectMarkers(img)
    n, F = b["cols"] * b["rows"], np.array(b["features"]).reshape(-1, 4, 2)
    if ids is None:
        return False, "未识别"
    worst = 0
    for c, i in zip(corners, ids.ravel()):
        k = i - b["firstId"]
        if not 0 <= k < n:
            return False, f"多出编号 {i}"
        worst = max(worst, err(c, H, F[k]))
    return len(ids) == n and worst < 1.0, f"ArucoDetector({name}) {len(ids)}/{n}, 编号与位置一致, 误差 {worst:.3f}px"


def check_radon(b, img, H):
    size = (b["cols"] - 1, b["rows"] - 1)
    ok, corners, meta = cv2.findChessboardCornersSBWithMeta(img, size, cv2.CALIB_CB_MARKER)
    if not ok:
        return False, "未识别"
    ideal = np.array(b["features"]).reshape(size[1], size[0], 2)[::-1]  # 按标记定向: 左下角起, 先右后上
    e = err(corners, H, ideal.reshape(-1, 2))
    marks = [(int(c), int(r)) for r, c in zip(*np.where(meta >= 3))]
    return e < 0.4 and len(marks) == 3, f"findChessboardCornersSB(MARKER) {len(corners)} 点, 误差 {e:.3f}px, 标记格 {marks}"


def blobs(img, dark=True):
    t = cv2.threshold(img, 0, 255, (cv2.THRESH_BINARY_INV if dark else cv2.THRESH_BINARY) + cv2.THRESH_OTSU)[1]
    n, _, st, ce = cv2.connectedComponentsWithStats(t)
    return st[1:], ce[1:]


def check_dotgrid(b, img, H):
    _, ce = blobs(img)
    q = apply_h(np.linalg.inv(H), ce) - b["margin"] - 0.5 - np.array(b["origin"])  # 以原点圆为 0 的格坐标
    e = float(np.abs(q * 2 - np.round(q * 2)).max() / 2 * b["px"])
    s = {tuple(v) for v in np.round(q * 2).astype(int)}
    want = {(2 * i, 2 * j) for i in range(-b["origin"][0], b["cols"] - b["origin"][0]) for j in range(-b["origin"][1], b["rows"] - b["origin"][1])}
    want |= {(i, 0) for i in range(-2 * b["origin"][0], 2 * (b["cols"] - b["origin"][0]) - 1)} - {(3, 0)}
    want |= {(0, j) for j in range(-2 * b["origin"][1], 2 * (b["rows"] - b["origin"][1]) - 1)} - {(0, 1)}
    return s == want and e < 1.0, f"几何核对: {len(ce)} 圆与文档布局{'一致' if s == want else '不一致'}, 误差 {e:.3f}px (无 VisionPro, 未实测识别)"


def check_ring(b, img, H):
    st, ce = blobs(img)
    n = b["cols"] * b["rows"]
    if len(ce) != n:
        return False, f"{len(ce)}/{n} 环"
    ideal = apply_h(H, b["features"])
    e = max(float(np.linalg.norm(ce - q, axis=1).min()) for q in ideal)
    return e < 0.6, f"环心质心 {n}/{n}, 误差 {e:.3f}px"


def check_lines(b, img, H):
    """线条类: 交点 / 十字中心附近竖线、横线的灰度重心与理论位置比较"""
    p, worst, g = b["px"], 0.0, 255.0 - cv2.warpPerspective(img, H @ np.array([[1 / b["px"], 0, 0.5 / b["px"]], [0, 1 / b["px"], 0.5 / b["px"]], [0, 0, 1.0]]),
                                                           (int((b["cols"] + 5) * b["px"]), int((b["rows"] + 5) * b["px"])), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP, borderValue=255).astype(float)
    r = int(p * 0.2)
    for x, y in b["features"]:
        x, y = x * p - .5, y * p - .5
        xi, yi = int(round(x)), int(round(y))
        # 交点外 0.2 格处取条带, 至少一侧有线
        cx, cy = [], []
        for s in (-1, 1):
            v = g[yi + s * r, xi - r + 3:xi + r - 2]
            u = g[yi - r + 3:yi + r - 2, xi + s * r]
            v, u = v - v.min(), u - u.min()
            if v.max() > 60:
                cx.append((v * np.arange(xi - r + 3, xi + r - 2)).sum() / v.sum())
            if u.max() > 60:
                cy.append((u * np.arange(yi - r + 3, yi + r - 2)).sum() / u.sum())
        if not cx or not cy:
            return False, "缺线"
        worst = max(worst, abs(np.mean(cx) - x), abs(np.mean(cy) - y))
    return worst < 0.6, f"几何核对: {len(b['features'])} 交点, 误差 {worst:.3f}px"


def check_cognexl(b, img, H):
    """按 VisionPro 文档描述核对: 白条 5×1 / 3×1、1/4 格黑边、端部邻白格、原点"""
    m, (ox, oy) = b["margin"], b["origin"]
    v = lambda x, y: img[tuple(np.round(apply_h(H, [(x + m, y + m)])[0][::-1]).astype(int))] > 128
    c0, r0 = ox - 5, oy - 4
    ok = all(v(c0 + .5 + k, r0 + .5) for k in range(5)) and all(v(c0 + 1.5, r0 + 1.5 + k) for k in range(3))
    ok &= not any(v(c0 + .5 + k, r0 + .12) for k in range(5)) and not any(v(c0 + 1.12, r0 + 1.5 + k) for k in range(3))
    ok &= v(c0 - .5, r0 + .5) and v(c0 + 5.5, r0 + .5) and v(c0 + 1.5, r0 + 4.5)
    ok &= all(v(j + .5, i + .5) == ((i + j) % 2 == 1) for i in range(b["rows"]) for j in range(b["cols"])
              if not (i == r0 and c0 <= j < c0 + 5) and not (j == c0 + 1 and r0 < i < r0 + 4))
    return bool(ok), "几何核对: 与文档描述" + ("一致" if ok else "不一致") + " (无 VisionPro, 未实测识别)"


CHECK = {3: check_caltab, 5: check_dm, 6: check_cognexl, 7: check_dotgrid, 8: check_hex, 9: check_charuco, 10: check_aruco,
         11: check_aprilgrid, 12: check_radon, 13: check_lines, 14: check_lines, 15: check_ring}

fails = 0
for b in json.loads((DIR / "boards.json").read_text("utf8")):
    if len(sys.argv) > 2 and not re.search(sys.argv[2], b["name"]):
        continue
    for name, img, H in views(b):
        try:
            ok, text = CHECK[b["type"]](b, img, H)
        except Exception as ex:
            ok, text = False, f"{type(ex).__name__}: {str(ex)[:160]}"
        fails += ok is False
        print({True: "通过", False: "失败", None: "跳过"}[ok], b["name"], name, text, flush=True)
print("失败", fails)
sys.exit(1 if fails else 0)
