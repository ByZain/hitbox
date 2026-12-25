"""Draws the wire routes to scale, seen from above. Usage, from this folder:
python3 routes.py OUT.html ../街霸6外壳/整件版_P1P/传感器坐标.csv ../街霸6外壳/分体版_A1mini/传感器坐标.csv routes.json"""
import csv
import json
import sys
from draw import BLUE, BROWN, GREEN, ORANGE, PURPLE, RED, Page, style

DARK = "#7f1d1d"
LEFT_KEYS = ["LEFT", "DOWN", "RIGHT", "UP"]
RIGHT_KEYS = ["X", "Y", "RB", "LB", "A", "B", "RT", "LT", "UP2"]
S = 4.4

# Boxes are x0, x1, y0, y1 in mm from the case centre, Y towards the back.
VERSIONS = [
    dict(name="整件版", width=260, mcu=(-127.2, -102.4, -34.8, -16.2), left=(-87.2, -67.2, -46.9, -4.9),
         right=(46.3, 88.3, -46.9, -26.9), charger=(91.3, 126.6, -35.2, -19.2), diode=(72.8, 84.8, -24.6, -15.6), plug=(48, 70, -24.9, -16.9),
         magnets=[(-117, -4), (-96.6, -9.5), (-13, -37), (58, -37), (78, -37)], battery=(-56.8, 27.8, -20.7, 39.8),
         dock=46, switch=-42, buttons=(-17.5, -5.5, 6.5), antenna=(-104.4, -102.4, -34.8, -16.2), seam=False),
    dict(name="分体版", width=296, mcu=(-140.8, -122.2, 21.7, 46.5), left=(-91, -71, -46.9, -4.9),
         right=(64, 106, -46.9, -26.9), charger=(109.3, 144.6, -35.2, -19.2), diode=(91, 103, -24.6, -15.6), plug=(66, 88, -24.9, -16.9),
         magnets=[(-130, -27), (-108, -27), (-119, -7), (-16.6, -37), (74, -37), (96, -37)], battery=(-53.5, 42.3, -20.7, 39.8),
         dock=56.2, switch=22, buttons=(-43.5, -31.5, -19.5), antenna=(-140.8, -122.2, 21.7, 23.7), seam=True),
]


class Plan(Page):
    def __init__(self, title, note, v, sensors):
        super().__init__(title, note)
        self.v = v
        self.sensors = sensors
        self.rect((-v["width"] / 2, v["width"] / 2, -50, 50), "", "#fff", 14)
        if v["seam"]:
            self.items.append('<line x1="700" y1="120" x2="700" y2="590" stroke="#999" stroke-width="2" stroke-dasharray="8 6"/>')
            self.text(700, 112, "中缝", "s", "#666", "middle")
        for key, label, fill in (("battery", "电池", "#fff1dc"), ("mcu", "主控", "#e8f1ff"), ("left", "左 4067", "#f1ecfb"),
                                 ("right", "右 4067", "#f1ecfb"), ("charger", "充电板", "#fde8e8"), ("diode", "CH213K", "#fde8e8"), ("plug", "电池插头", "#fff1dc")):
            self.rect(v[key], label, fill)
        self.rect(v["antenna"], "", "#d62828", 0)
        for point in v["magnets"]:
            x, y = self.at(point)
            self.items.append(f'<circle cx="{x}" cy="{y}" r="{5 * S}" fill="none" stroke="#999" stroke-width="1.6" stroke-dasharray="5 4"/>')
        self.rect((v["dock"] - 13, v["dock"] + 13, 43, 50), "磁吸口", "#fde8e8")
        self.rect((v["switch"] - 6, v["switch"] + 6, 43, 50), "开关", "#fde8e8")
        for x, label in zip(v["buttons"], ("Select", "Start", "Home")):
            self.rect((x - 4, x + 4, 40, 47), "", "#eee")
            self.text(*self.at((x, 51.5)), label, "s", "#444", "middle")
        for name, (x, y) in sensors.items():
            px, py = self.at((x, y))
            self.items.append(f'<rect x="{px - 7}" y="{py - 5}" width="14" height="10" rx="2" fill="#15803d"/>')

    def at(self, point):
        return 700 + point[0] * S, 355 - point[1] * S

    def rect(self, box, label, fill, radius=5):
        x0, x1, y0, y1 = box
        px, py = self.at((x0, y1))
        w, h = (x1 - x0) * S, (y1 - y0) * S
        self.items.append(f'<rect x="{px:.1f}" y="{py:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{radius}" fill="{fill}" stroke="#666" stroke-width="1.6"/>')
        if label:
            self.text(px + w / 2, py + h / 2 + 5, label, "p", "#444", "middle")

    def lane(self, points, color, width=4, shift=(0, 0)):
        self.wire([(round(self.at(p)[0] + shift[0], 1), round(self.at(p)[1] + shift[1], 1)) for p in points], color, width)

    def names(self):
        for name, (x, y) in self.sensors.items():
            px, py = self.at((x, y))
            channel = (LEFT_KEYS if name in LEFT_KEYS else RIGHT_KEYS).index(name)
            self.text(px, py - 10, f"{name} · C{channel}", "s", anchor="middle")


# Order of the lines in routes.json: colour, width, and a pixel offset that keeps stacked wires visible.
BUNDLES = [(BLUE, 8, (0, 0)), (RED, 4, (-3, 3)), (PURPLE, 3, (-6, 6)), (RED, 4, (0, 0)),
           (DARK, 4, (5, -4)), (ORANGE, 5, (0, 0)), (BROWN, 3, (0, 0)), (BLUE, 6, (0, 0))]


def power(v, sensors, routes):
    p = Plan(f"{v['name']} · 走线 A：电源和主控线束", "从上往下看，按比例绘制，图的下方靠近玩家。先铺这一层。", v, sensors)
    for points, (color, width, shift) in zip(routes, BUNDLES):
        p.lane(points, color, width, shift)
    rows = [(RED, "磁吸口 1 → CH213K → 充电板 IN+；磁吸口 5 → IN−；电源开关 → 主控 5V。每段都带一根 GND。"),
            (DARK, "充电板 BAT+ → 电源开关。从右 4067 上方走。"),
            (ORANGE, "电池两根粗线 → 对接插头 → 充电板的 BAT+、BAT−。从右 4067 上方走，最后插。"),
            (BLUE, "主线束：右 4067 的 S0～S3、SIG、3V3、H3V3、GND，共 8 根。左 4067 从旁边并进来，它的 SIG 单独一根。"),
            (PURPLE, "磁吸信号：触点 3、4，加上触点 1 的 5V 检测线和 BAT+ 电量检测线，共 4 根细线。"),
            (BROWN, "功能键：Select、Start、Home 各一根，三颗共用一根 GND。")]
    for i, (color, label) in enumerate(rows):
        p.wire([(60, 622 + i * 28), (100, 622 + i * 28)], color, 6); p.text(114, 628 + i * 28, label)
    notes = ["· 电池上方只有 1.6 mm，不要走线。电池四周不留尖锐焊点。",
             "· 红条是主控的天线端，周围 15 mm 内只留焊到主控脚上的线，多余的线不要塞在那里。",
             "· SIG 模拟线与一根 GND 绞在一起，尽量不紧贴 S0～S3。每根线多留 30 mm，方便翻开维修。",
             "· 100k、68k 分压电阻焊在主控这一端；DET 的 10k 焊在磁吸口这一端。",
             "· 充电板正面朝上，USB-C 朝右，从外壳右壁露出。虚线圆是底板里的收纳磁铁，右 4067 背面先贴绝缘胶带。"]
    if v["seam"]:
        notes.insert(1, "· 开关的两组线从磁吸触点座下方穿过，那里只有 3.5 mm 高。用 26 AWG 软线，一根挨一根平铺。")
    else:
        notes.insert(1, "· 电池左侧竖缝只有 5.2 mm 宽、6.2 mm 高，最多有三束线并行，要上下叠放，不要套热缩管。先放几根线试一下再全部焊。")
        notes.insert(2, "· 开关的两组线和功能键的线，从电池后侧挡筋的缺口（左后角）穿到竖缝里。")
    p.lines(60, 806, notes, 25)
    return p


def signals(v, sensors):
    p = Plan(f"{v['name']} · 走线 B：霍尔信号线", "从上往下看，按比例绘制。每颗霍尔一根绿色 OUT 线，走在传感器板下面。", v, sensors)
    top = v["left"][3]
    above = sorted((k for k in LEFT_KEYS if sensors[k][1] > -4), key=lambda k: sensors[k][0])
    for i, key in enumerate(above):  # Outer keys take the lower lane, which avoids crossings.
        x, y = sensors[key]
        entry = v["left"][0] + (i + 1) * (v["left"][1] - v["left"][0]) / (len(above) + 1)
        lane = top + 1 + 0.75 * (i if x < entry else len(above) - 1 - i)
        p.lane([(x, y), (x, lane), (entry, lane), (entry, top)], GREEN, 2.6)
    for key in LEFT_KEYS:
        x, y = sensors[key]
        if y <= -4:
            p.lane([(x, y), (v["left"][1], y)], GREEN, 2.6)
    # The right multiplexer lies flat with its channel pads towards the player.
    x0, x1, y0, _ = v["right"]
    for i, key in enumerate(RIGHT_KEYS):
        x, y = sensors[key]
        pad, step = x1 - 2 - i * 2.54, i * 0.42
        if y > -15:
            lane = -4.6 - step
            p.lane([(x, y), (x, lane), (x1 + 0.4 + step, lane), (x1 + 0.4 + step, y0 - 0.4 - step * 0.6), (pad, y0 - 0.4 - step * 0.6), (pad, y0 + 1)], GREEN, 2)
        else:
            p.lane([(x, y), (x, y0 - 0.4 - step * 0.6), (pad, y0 - 0.4 - step * 0.6), (pad, y0 + 1)], GREEN, 2)
    p.names()
    p.lines(60, 625, ["· 绿色方块是霍尔，旁边写的是键名和 4067 通道号。从底面焊接时，左右与图相反。",
                      "· 图上没画 H3V3 和 GND：它们在相邻霍尔之间一颗一颗串过去，左右两半各串一条。",
                      "· 左半的 H3V3 从主控旁的 P-MOS 直接取；右半的走主线束。GND 两半都接到主控 GND。",
                      "· 传感器板底面到底板约 6 mm，用 30 AWG 线，焊点不要高于 3 mm。",
                      "· 图上只表示从哪里接到哪里。遇到立柱就绕开，不用严格照着拐弯。",
                      "· 右 4067 横放，通道脚朝玩家，从右到左是 C0～C15。右半的线从它的右端绕到前边。",
                      "· 每焊好一根，就在 4067 那头贴上通道号标签。",
                      "· 100nF 焊在霍尔旁边，见接线图的图 3。"])
    p.lines(60, 830, ["键号对照：左半 = 通道号；右半 = 通道号 + 16。校准时 press 后面填的是键号。"], cls="b")
    return p


def load(path):
    with open(path, encoding="utf-8-sig") as f:
        sensors = {r["键名"]: (float(r["传感器X_mm"]), float(r["传感器Y_mm"])) for r in csv.DictReader(f)}
    missing = set(LEFT_KEYS + RIGHT_KEYS) ^ set(sensors)
    if missing:
        raise SystemExit(f"{path}: unexpected or missing keys {missing}")
    return sensors


if __name__ == "__main__":
    pages = []
    with open(sys.argv[4], encoding="utf-8") as f:
        routes = json.load(f)
    for version, path in zip(VERSIONS, sys.argv[2:4]):
        sensors = load(path)
        pages += [power(version, sensors, routes[version["name"]]), signals(version, sensors)]
    with open(sys.argv[1], "w") as out:
        out.write(f'<!DOCTYPE html><html lang="zh"><meta charset="utf-8"><title>走线图</title><style>{style}</style><body>{"".join(p.svg() for p in pages)}</body></html>')
