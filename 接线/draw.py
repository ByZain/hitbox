"""Draws the hand-soldering diagrams. Usage: python3 draw.py OUT.html"""
import sys
from html import escape

RED, ORANGE, PINK, BLACK = "#d62828", "#e07b00", "#c2188b", "#222"
BLUE, GREEN, PURPLE, BROWN, TEAL = "#1d5fd1", "#15803d", "#7b2cbf", "#8a5a2b", "#0e7c86"


class Page:
    def __init__(self, title, note):
        self.items = [f'<text x="40" y="48" class="h">{escape(title)}</text>',
                      f'<text x="40" y="76" class="n">{escape(note)}</text>']

    def text(self, x, y, s, cls="t", color=BLACK, anchor="start"):
        self.items.append(f'<text x="{x}" y="{y}" class="{cls}" fill="{color}" text-anchor="{anchor}">{escape(s)}</text>')

    def lines(self, x, y, rows, step=23, cls="t"):
        for i, row in enumerate(rows):
            self.text(x, y + i * step, row, cls)

    def box(self, x, y, w, h, title, left=(), right=(), sub="", fill="#f6f7f9"):
        """left/right: (name, y offset). Returns {name: (x, y)}."""
        self.items.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="8" fill="{fill}" stroke="#444" stroke-width="2"/>')
        self.text(x + w / 2, y + 24, title, "b", anchor="middle")
        if sub:
            self.text(x + w / 2, y + 44, sub, "s", anchor="middle")
        pins = {}
        for names, px, tx, anchor in ((left, x, x + 14, "start"), (right, x + w, x + w - 14, "end")):
            for name, dy in names:
                pins[name] = (px, y + dy)
                self.items.append(f'<circle cx="{px}" cy="{y + dy}" r="5" fill="#fff" stroke="#444" stroke-width="2"/>')
                self.text(tx, y + dy + 5, name, "p", anchor=anchor)
        return pins

    def wire(self, points, color, width=3):
        path = " ".join(f"{x},{y}" for x, y in points)
        self.items.append(f'<polyline points="{path}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linejoin="round"/>')

    def dot(self, x, y, color):
        self.items.append(f'<circle cx="{x}" cy="{y}" r="5.5" fill="{color}"/>')

    def part(self, x, y, label, vertical=False):
        """A two-lead part centred on a wire."""
        w, h = (30, 52) if vertical else (58, 24)
        self.items.append(f'<rect x="{x - w / 2}" y="{y - h / 2}" width="{w}" height="{h}" rx="3" fill="#fff3c4" stroke="#444" stroke-width="1.8"/>')
        if vertical:
            self.items.append(f'<text transform="translate({x + 5},{y}) rotate(-90)" class="p" text-anchor="middle">{label}</text>')
        else:
            self.text(x, y + 5, label, "p", anchor="middle")

    def gnd(self, x, y):
        self.wire([(x, y), (x, y + 12)], BLACK)
        for i, half in enumerate((13, 8, 3)):
            self.wire([(x - half, y + 12 + i * 5), (x + half, y + 12 + i * 5)], BLACK, 2.5)

    def flag(self, x, y, label, color, left=False):
        """Named net: every flag with the same name is one electrical node."""
        w = 11 * len(label) + 16
        x0 = x - w if left else x
        self.items.append(f'<rect x="{x0}" y="{y - 13}" width="{w}" height="26" rx="13" fill="{color}"/>')
        self.items.append(f'<text x="{x0 + w / 2}" y="{y + 5}" class="p" fill="#fff" text-anchor="middle">{label}</text>')

    def svg(self):
        return f'<section><svg viewBox="0 0 1400 980">{"".join(self.items)}</svg></section>'


def power():
    p = Page("图 1 · 手柄：电源与磁吸口", "先焊这一页。电池最后接。黑色接地符号全部连在一起，同色圆标签同名即相连。")
    d = p.box(40, 150, 150, 330, "磁吸口", right=[("1  5V", 80), ("2  DET", 130), ("3  接收器发", 180), ("4  接收器收", 230), ("5  GND", 290)], sub="手柄侧 平触点")
    f = p.box(330, 150, 180, 130, "防倒灌 CH213K", left=[("3  VI", 80)], right=[("2  VO", 80), ("1  GND", 110)], sub="电只能向右流")
    c = p.box(640, 150, 200, 250, "2 A 充电板", left=[("IN+", 80), ("IN−", 120)], right=[("BAT+", 80), ("BAT−", 120)], sub="IP2312 板")
    p.text(740, 335, "USB-C 口露在外壳上", "s", anchor="middle"); p.text(740, 357, "插 5V 充电头快充", "s", anchor="middle")
    s = p.box(930, 190, 110, 80, "电源开关", left=[("2 中间", 40)], right=[("1", 40)])
    m = p.box(1120, 130, 230, 520, "ESP32-S3-Zero", left=[("5V", 100), ("GND", 160), ("GPIO4", 300), ("GPIO7", 370), ("GPIO9", 430), ("GPIO8", 480)], sub="手柄主控")
    b = p.box(640, 450, 150, 110, "电池 3.7 V", right=[("+", 55), ("−", 90)], sub="必须带保护板")
    p.wire([d["1  5V"], f["3  VI"]], RED); p.text(200, 220, "粗线", "s")
    p.wire([f["2  VO"], c["IN+"]], RED); p.wire([f["1  GND"], (535, 260)], BLACK); p.gnd(535, 260)
    p.wire([d["5  GND"], (211, 440)], BLACK); p.gnd(211, 440)
    p.wire([c["IN−"], (615, 270)], BLACK); p.gnd(615, 270)
    # DET identity resistor
    p.wire([d["2  DET"], (255, 280)], BROWN); p.part(224, 280, "10k"); p.gnd(255, 280)
    # battery side
    p.wire([c["BAT+"], s["2 中间"]], ORANGE); p.wire([s["1"], m["5V"]], RED)
    p.wire([c["BAT−"], (865, 270)], BLACK); p.gnd(865, 270)
    p.wire([m["GND"], (1090, 290)], BLACK); p.gnd(1090, 290)
    p.dot(895, 230, ORANGE); p.wire([(895, 230), (895, 505), b["+"]], ORANGE); p.wire([b["−"], (815, 540)], BLACK); p.gnd(815, 540)
    # battery divider
    p.dot(895, 430, ORANGE); p.wire([(895, 430), m["GPIO4"]], ORANGE); p.part(950, 430, "100k")
    p.dot(1025, 430, ORANGE); p.wire([(1025, 430), (1025, 520)], ORANGE); p.part(1025, 480, "100k", True); p.gnd(1025, 520)
    # dock sense divider
    p.dot(275, 230, RED); p.wire([(275, 230), (275, 640), (1000, 640), (1000, 600), (1070, 600), (1070, 500), m["GPIO7"]], RED)
    p.part(480, 640, "68k")
    p.dot(620, 640, RED); p.wire([(620, 640), (620, 730)], RED); p.part(620, 690, "100k", True); p.gnd(620, 730)
    # UART
    p.wire([d["3  接收器发"], (250, 330), (250, 790), (1030, 790), (1030, 680), (1085, 680), (1085, 560), m["GPIO9"]], PURPLE)
    p.wire([d["4  接收器收"], (232, 380), (232, 830), (1060, 830), (1060, 710), (1100, 710), (1100, 610), m["GPIO8"]], TEAL)
    p.part(560, 830, "1k")
    p.lines(60, 885, ["· 磁吸口从手柄上方看：触点 1（5V）在最右的宽槽侧，触点 5（GND）在最左的窄槽侧。",
                      "· CH213K 挡住倒灌：插着充电头时，触点和电脑不会带上充电头的电。买不到就用 1N5822 二极管，有环的一端朝充电板。",
                      "· 两个 USB-C 不要弄混：充电板上的用来充电，主控上的只用来刷机，刷机前先关电源开关。"])
    p.lines(1120, 690, ["5V、BAT 和电源 GND：26 AWG", "电池：用它自带的引线", "其余：30 AWG 细线"], cls="s")
    return p


def signals():
    p = Page("图 2 · 手柄：主控、多路复用器和功能键", "两片 4067 的四根地址线并联。按板上丝印找脚，不要按图上的位置数脚。")
    m = p.box(560, 130, 280, 640, "ESP32-S3-Zero",
              left=[("GPIO10", 90), ("GPIO11", 125), ("GPIO12", 160), ("GPIO13", 195), ("GPIO1", 250), ("GPIO5", 420), ("GPIO6", 490), ("GPIO3", 560)],
              right=[("GPIO2", 250), ("3V3", 390), ("TX (43)", 470), ("GND", 580)], sub="手柄主控")
    names = [("S0", 90), ("S1", 125), ("S2", 160), ("S3", 195), ("SIG", 250), ("VCC", 310), ("EN", 350), ("GND", 390)]
    a = p.box(130, 130, 190, 420, "CD74HC4067 左半", right=names)
    b = p.box(1080, 130, 190, 420, "CD74HC4067 右半", left=names)
    for i, (gpio, s) in enumerate((("GPIO10", "S0"), ("GPIO11", "S1"), ("GPIO12", "S2"), ("GPIO13", "S3"))):
        y = m[gpio][1]
        p.wire([a[s], m[gpio]], BLUE)
        x1, x2, top = 530 - i * 24, 890 + i * 24, 112 - i * 7
        p.dot(x1, y, BLUE)
        p.wire([(x1, y), (x1, top), (x2, top), (x2, y), b[s]], BLUE, 2.4)
    p.wire([a["SIG"], m["GPIO1"]], GREEN); p.text(400, 372, "左半模拟信号", "s")
    p.wire([m["GPIO2"], b["SIG"]], GREEN); p.text(910, 372, "右半模拟信号", "s")
    for box, sign in ((a, 1), (b, -1)):
        x, y = box["VCC"]; p.wire([(x, y), (x + sign * 30, y)], PINK); p.flag(x + sign * 30, y, "3V3", PINK, sign < 0)
        ye, yg = box["EN"][1], box["GND"][1]
        p.wire([(x, ye), (x + sign * 40, ye), (x + sign * 40, yg)], BLACK); p.wire([(x, yg), (x + sign * 40, yg)], BLACK)
        p.gnd(x + sign * 40, yg)
    for gpio, label in (("GPIO5", "Select"), ("GPIO6", "Start"), ("GPIO3", "Home")):
        y = m[gpio][1]
        k = p.box(390, y - 25, 100, 50, "", left=[(" ", 25)], right=[("", 25)], fill="#e8f1ff")
        p.text(440, y + 5, label, "p", anchor="middle")
        p.wire([k[""], m[gpio]], BROWN); p.wire([k[" "], (360, y)], BLACK)
    p.wire([(360, 550), (360, 690)], BLACK); p.dot(360, 620, BLACK); p.gnd(360, 690)
    p.wire([m["GND"], (880, 710)], BLACK); p.gnd(880, 710)
    # sensor power switch
    q = p.box(1010, 600, 190, 160, "P-MOS  AO3401", left=[("2  S 源极", 55), ("1  G 栅极", 125)], right=[("3  D", 55)])
    y3 = m["3V3"][1]
    p.wire([m["3V3"], (950, y3), (950, 655), q["2  S 源极"]], PINK); p.dot(900, y3, PINK)
    p.wire([(900, y3), (900, 555)], PINK); p.flag(868, 568, "3V3", PINK)
    p.wire([m["TX (43)"], (870, 600), (870, 650), (920, 650), (920, 725), q["1  G 栅极"]], TEAL)
    p.dot(980, 725, TEAL); p.wire([(980, 725), (980, 655)], TEAL); p.dot(980, 655, PINK)
    p.part(980, 690, "100k", True)
    p.wire([q["3  D"], (1235, 655)], ORANGE); p.flag(1235, 655, "H3V3", ORANGE)
    p.lines(60, 830, ["· 3V3 是主控板的 3V3 脚，常通，给两片 4067 供电。",
                      "· H3V3 是经过 P-MOS 之后的 3.3 V，只给霍尔供电，手柄休眠时会断开。见图 3 和图 4。",
                      "· 轻触开关不需要电阻。右半的地址线、SIG、3V3、H3V3 和 GND 共 8 根线跨过中缝，扎成一束。",
                      "· AO3401 的脚位：1 栅极、2 源极、3 漏极。先核对你买到的型号。"])
    return p


def halls(title, note, keys, base):
    p = Page(title, note)
    rows = 5
    for i, name in enumerate(keys):
        col, row = divmod(i, rows)
        x, y = 60 + col * 440, 140 + row * 132
        s = p.box(x + 170, y, 130, 96, f"{name}", left=[("1", 34), ("3", 74)], right=[("2", 54)], fill="#eefaf0")
        p.text(x + 192, y + 39, "VCC", "s"); p.text(x + 192, y + 79, "GND", "s"); p.text(x + 252, y + 80, "OUT", "s")
        yv, yg = s["1"][1], s["3"][1]
        p.wire([s["1"], (x + 74, yv)], ORANGE); p.flag(x + 74, yv, "H3V3", ORANGE, True)
        p.wire([s["3"], (x + 60, yg)], BLACK); p.gnd(x + 60, yg)
        p.dot(x + 125, yv, ORANGE); p.dot(x + 125, yg, BLACK)
        p.wire([(x + 125, yv), (x + 125, yg)], BLACK, 2)
        p.items.append(f'<rect x="{x + 100}" y="{(yv + yg) / 2 - 11}" width="50" height="22" rx="3" fill="#fff3c4" stroke="#444" stroke-width="1.8"/>')
        p.text(x + 125, (yv + yg) / 2 + 5, "100nF", "s", anchor="middle")
        p.wire([s["2"], (x + 335, s["2"][1])], GREEN); p.flag(x + 335, s["2"][1], f"C{i}", GREEN)
        p.text(x + 172, y + 114, f"键号 {base + i}", "s")
    # SOT-23 close-up, seen from the marked side
    x, y = 990, 160
    p.text(x, y, "霍尔 SOT-23 脚位", "b"); p.text(x, y + 24, "正面朝上（有字的一面）", "s")
    p.items.append(f'<rect x="{x + 70}" y="{y + 90}" width="170" height="86" rx="8" fill="#444"/>')
    p.text(x + 155, y + 139, "49E", "b", "#fff", "middle")
    for px, py, label, color, ty in ((x + 95, y + 176, "1  VCC", ORANGE, 232), (x + 185, y + 176, "2  OUT", GREEN, 232), (x + 140, y + 60, "3  GND", BLACK, 50)):
        p.items.append(f'<rect x="{px}" y="{py}" width="30" height="30" fill="#bbb" stroke="#444"/>')
        p.text(px + 15, y + ty, label, "p", color, "middle")
    p.lines(x, y + 280, ["优信 49E 商品页是这个顺序，先焊一颗试。",
                         "先焊一颗：VCC 接 3.3 V，OUT 对 GND",
                         "应约 1.65 V，靠近磁铁时会变化。",
                         "测不对就停下，别批量焊。"], cls="t")
    p.lines(x, y + 400, [f"· C0～C{len(keys) - 1} 接本侧 4067 的同名脚。", "· 其余通道空着。",
                         "· 100nF 紧贴霍尔，跨在 VCC 和 GND 上。", "· H3V3 和 GND 可以从一颗串到下一颗。",
                         "· 每颗的 OUT 必须单独走线。", "· 测量前打开手柄电源，否则 H3V3 没电。"])
    return p


def receiver():
    p = Page("图 5 · 接收器", "整块接收器由电脑的 USB-C 供电。先单独做好并测过，再接触手柄。")
    m = p.box(80, 150, 270, 520, "ESP32-S3-Zero", right=[("5V", 100), ("GPIO2", 180), ("GND", 240), ("3V3", 310), ("GPIO1", 365), ("GPIO5", 420), ("GPIO6", 475)], sub="接收器主控")
    t = p.box(600, 170, 230, 230, "限流开关 SY6280AAC", left=[("5  IN", 80), ("4  EN", 160), ("2  GND", 205)], right=[("1  OUT", 80), ("3  ISET", 150)], sub="SOT-23-5，配转接板焊")
    d = p.box(1170, 170, 160, 480, "磁吸口", left=[("1  5V", 80), ("2  DET", 230), ("3  TX", 310), ("4  RX", 380), ("5  GND", 440)], sub="接收器侧 弹针")
    p.wire([m["5V"], t["5  IN"]], RED); p.wire([t["1  OUT"], d["1  5V"]], RED)
    p.dot(480, 250, RED); p.wire([(480, 250), (480, 290)], RED); p.part(480, 285, "10µF"); p.gnd(480, 297)
    p.dot(980, 250, RED); p.wire([(980, 250), (980, 290)], RED); p.part(980, 285, "10µF"); p.gnd(980, 297)
    p.wire([m["GPIO2"], t["4  EN"]], TEAL); p.dot(540, 330, TEAL)
    p.wire([(540, 330), (540, 405)], TEAL); p.part(540, 370, "100k", True); p.gnd(540, 405)
    p.wire([t["2  GND"], (585, 375), (585, 398)], BLACK); p.gnd(585, 398)
    p.wire([t["3  ISET"], (880, 320), (880, 385)], BROWN); p.part(880, 355, "10k", True); p.gnd(880, 385)
    p.wire([m["GND"], (390, 390)], BLACK); p.gnd(390, 390)
    # DET
    p.wire([m["3V3"], (680, 460), (680, 515)], PINK); p.part(440, 460, "10k")
    p.wire([(680, 515), (1000, 515), (1000, 400), d["2  DET"]], BROWN); p.dot(680, 515, BROWN)
    p.wire([m["GPIO1"], (680, 515)], BROWN); p.part(500, 515, "1k")
    p.wire([m["GPIO5"], (1040, 570), (1040, 480), d["3  TX"]], PURPLE); p.part(760, 570, "1k")
    p.wire([m["GPIO6"], (1080, 625), (1080, 550), d["4  RX"]], TEAL)
    p.wire([d["5  GND"], (1130, 610)], BLACK); p.gnd(1130, 610)
    p.lines(60, 740, ["· SY6280AAC 只有 5 只脚：1、2、3 脚焊转接板第 1、2、3 个焊盘，4 脚焊第 4 个，5 脚焊第 6 个。",
                      "· ISET 的 10k 把输出限在约 0.7 A，照顾电脑 USB 口。充电板会自动把电流降到这个范围内。",
                      "· 触点排列要与手柄镜像对上：吸合时 1 对 1、5 对 5。装壳前用万用表逐个触点量通断。",
                      "· 请插电脑的 USB 3 口或 USB-C 口，老式 USB 2.0 口可能供不足电。",
                      "· 上电检查：没吸手柄时触点 1 对 5 应为 0 V。用 10k 电阻连接触点 2 和 5，触点 1 应变成约 5 V。"])
    return p


def checklist():
    p = Page("图 6 · 焊接顺序与逐步检查", "每焊完一步就量一次。没通过不要往下走。")
    steps = [("接收器", "照图 5 焊好，刷 receiver.bin。电脑认出手柄，触点 1 的 0 V 和 5 V 切换正常。"),
             ("手柄电源", "照图 1 焊好，先不接电池。触点 1 对 5 不短路。给充电板插 5V 时，触点 1 应接近 0 V。"),
             ("电源开关", "拨到开时脚 1、2 相通，拨到关时不通。测完拨回关。"),
             ("手柄主控", "用它的 USB-C 刷 controller.bin。开关保持关，先用这个口供电做后面几步。"),
             ("一颗霍尔", "照图 2、图 3 焊左 4067、P-MOS 和 LEFT 一颗。H3V3 约 3.3 V，C0 约 1.65 V。"),
             ("看读数", "吸上接收器，在串口输入 raw。按住 LEFT，键号 0 的读数变化应大于 120。"),
             ("其余霍尔", "先左半后右半。每焊一颗就用 raw 看一次，发现问题当场改。"),
             ("接电池", "拔掉主控 USB，核对电池正负极再插。只接电池时充电板 IN+ 应接近 0 V。发烫立刻拔掉。"),
             ("校准", "依次输入 rest、press 键号、save。")]
    for i, (name, text) in enumerate(steps):
        y = 140 + i * 62
        p.items.append(f'<rect x="60" y="{y - 20}" width="26" height="26" rx="4" fill="#fff" stroke="#444" stroke-width="2"/>')
        p.text(104, y, f"{i + 1}. {name}", "b"); p.text(290, y, text)
    p.text(60, 735, "线色对照", "b")
    for i, (color, label) in enumerate(((RED, "5V / 系统电源"), (ORANGE, "电池 / H3V3"), (PINK, "3V3"), (BLACK, "GND"), (BLUE, "地址线"), (GREEN, "模拟信号"), (PURPLE, "接收器发"), (TEAL, "接收器收 / 控制"), (BROWN, "识别 / 按键"))):
        x, y = 60 + (i % 5) * 260, 770 + (i // 5) * 36
        p.wire([(x, y), (x + 40, y)], color, 6); p.text(x + 52, y + 5, label)
    p.lines(60, 870, ["这套电路没有在真机上验证过，请逐步通电。锂电池短路会起火：焊接时电池不要接在板上，裸露的正负极用胶带包好。"])
    return p


pages = [power(), signals(),
         halls("图 3 · 左半 4 个磁轴", "每颗霍尔接法完全一样，只有通道号不同。", ["LEFT", "DOWN", "RIGHT", "UP"], 0),
         halls("图 4 · 右半 9 个磁轴", "接到右半那片 4067。上排 C0～C3，下排 C4～C7，右拇指的第二个“上”键 UP2 是 C8。", ["X", "Y", "RB", "LB", "A", "B", "RT", "LT", "UP2"], 16),
         receiver(), checklist()]
style = """@page{size:A4 landscape;margin:6mm}body{margin:0;background:#fff}section{break-after:page}section:last-child{break-after:auto}
svg{width:285mm;height:197mm;display:block}text{font-family:'PingFang SC','Microsoft YaHei','WenQuanYi Zen Hei',sans-serif}
.h{font-size:30px;font-weight:700}.n{font-size:18px;fill:#555}.b{font-size:18px;font-weight:700}.t{font-size:17px}.p{font-size:15px}.s{font-size:14px}"""
if __name__ == "__main__":
    open(sys.argv[1], "w").write(f'<!DOCTYPE html><html lang="zh"><meta charset="utf-8"><title>接线图</title><style>{style}</style><body>{"".join(p.svg() for p in pages)}</body></html>')
