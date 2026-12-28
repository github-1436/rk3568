#!/usr/bin/env python3
"""把 24/32-bit BMP 开机 logo 转成 Linux 内核 pnmtologo 可用的 P3 PPM。

用法:
    python logo_bmp_to_ppm.py <input.bmp> <output.ppm> [colors] [rotate] [preview.png] [fbflip] [y_shift]

    rotate: none(默认) / cw(顺时针90°) / ccw(逆时针90°) / 180 / transpose(矩阵转置) / upright
      - transpose: 矩阵转置，fb 内容 = BMP 转置（当前面板转置扫描映射的原始转法）
      - upright:  把 BMP 里原本侧躺的 logo 摆正成横屏可读（1280x800 居中，黑底），
                  再按面板映射输出 800x1280 的 PPM；第 5 个参数 preview.png
                  会保存摆正后的 1280x800 屏显预览图。
    fbflip: none(默认) / flipud(上下翻转) / fliplr(左右翻转) / 180
      仅对最终写入 fb 的 P 图再施加翻转，用来修正实板显示整体镜像。
      当前实板：upright 默认输出会让屏幕显示成左右镜像，故用 `... 224 upright <preview> flipud`
      （P 上下翻转 == 让屏幕可见画面左右翻转回来）。
    y_shift: 整数(默认 0)，把 logo 横条在 1280x800 可见画面里垂直平移的像素数，
      负数=往上移（例：-30 表示中心上移 30 px）；preview.png 与最终 P 同步生效。
    注意：输出分辨率必须 <= 实际 fb 的 xres × yres，否则
    fb_logo.c 的 fb_do_show_logo() 会直接 return，logo 完全不显示。

说明:
  - 内核 7.3.8 的 pnmtologo 只接受 ASCII PNM (P1/P2/P3)，不接受 P6 二进制。
  - CONFIG_LOGO_LINUX_CLUT224 最多 224 色。本脚本用于当前灰度 logo
    (logo_kernel.bmp 是纯灰度 1280x800 24bpp)：把 256 级灰度均匀压缩到
    colors 级(默认 224)，并保留 0(纯黑) 和 255(纯白) 两端。
  - 若输入含彩色像素会直接报错退出（需先自行量化到 <=224 色）。
"""
import struct
import sys
import zlib


def write_png_gray(path, img, w, h):
    """纯标准库写 8bit 灰度(按 RGB 输出) PNG，用于生成屏幕预览图。"""
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))
    raw = bytearray()
    for row in img:
        raw.append(0)
        for v in row:
            raw.extend((v, v, v))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise SystemExit("not a BMP file: %s" % path)
    off = struct.unpack_from("<I", data, 10)[0]
    hdr_size = struct.unpack_from("<I", data, 14)[0]
    if hdr_size < 40:
        raise SystemExit("unsupported BMP header size %d" % hdr_size)
    w, h, planes, bpp, comp, imgsz = struct.unpack_from("<iiHHII", data, 18)
    if comp != 0 or planes != 1 or bpp not in (24, 32):
        raise SystemExit("unsupported BMP: bpp=%d comp=%d" % (bpp, comp))
    top_down = h < 0
    h = abs(h)
    bytes_pp = bpp // 8
    stride = (w * bytes_pp + 3) & ~3
    rows = []
    for y in range(h):
        yy = y if top_down else (h - 1 - y)
        base = off + yy * stride
        row = data[base:base + w * bytes_pp]
        rows.append(row)
    return w, h, bytes_pp, rows


def rotate_img(img, rotate):
    """img: list[row][col]。rotate: none / cw(顺时针90) / ccw(逆时针90) / 180 / transpose(矩阵转置)"""
    h = len(img)
    w = len(img[0])
    if rotate in ("none", "0", "", "upright"):
        return img, w, h
    if rotate == "180":
        return [row[::-1] for row in img[::-1]], w, h
    if rotate == "cw":
        return [[img[h - 1 - c][r] for c in range(h)] for r in range(w)], h, w
    if rotate == "ccw":
        return [[img[c][w - 1 - r] for c in range(h)] for r in range(w)], h, w
    if rotate == "transpose":
        # 矩阵转置：new[r][c] = old[c][r]，宽高互换。本屏 fb 为 800x1280 竖排，
        # 但面板初始化按行列转置扫描（等效 MADCTL MV），所以 logo 矩阵要转置。
        return [[img[c][r] for c in range(h)] for r in range(w)], h, w
    raise SystemExit("rotate must be one of: none, cw, ccw, 180, transpose")


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    ncolors = int(sys.argv[3]) if len(sys.argv) > 3 else 224
    rotate = (sys.argv[4] if len(sys.argv) > 4 else "none").lower()
    preview_path = sys.argv[5] if len(sys.argv) > 5 else None
    fbflip = (sys.argv[6] if len(sys.argv) > 6 else "none").lower()
    y_shift = int(sys.argv[7]) if len(sys.argv) > 7 else 0
    if not 2 <= ncolors <= 224:
        raise SystemExit("colors must be in [2, 224]")
    w, h, bytes_pp, rows = read_bmp(src)

    # 灰度检测 + 建立 224 级映射
    levels = ncolors - 1  # 映射下标 0..levels
    lut = []
    for v in range(256):
        idx = (v * levels + 127) // 255
        gray = (idx * 255 + levels // 2) // levels
        lut.append(gray)

    img = []
    palette = set()
    for row in rows:
        line = []
        for x in range(w):
            b = row[x * bytes_pp]
            g = row[x * bytes_pp + 1]
            r = row[x * bytes_pp + 2]
            if not (r == g == b):
                raise SystemExit("image is not grayscale; quantization to %d colors unsupported" % ncolors)
            v = lut[r]
            palette.add(v)
            line.append(v)
        img.append(line)
    if len(palette) > ncolors:
        raise SystemExit("internal error: %d colors > %d" % (len(palette), ncolors))

    img, w, h = rotate_img(img, rotate)
    if rotate == "upright":
        # 1) 原 BMP 内容本身是侧躺的竖列；整体顺时针转 90° 得到正向可读的品牌横条
        up, uw, uh = rotate_img(img, "cw")      # 800 x 1280, 横排文字居中
        # 2) 取非黑 bbox，放到物理横屏 1280x800 的正中央（黑底）
        Wp, Hp = len(up[0]), len(up)
        minx, maxx, miny, maxy = Wp, -1, Hp, -1
        for y in range(Hp):
            line = up[y]
            for x in range(Wp):
                if line[x] > 16:
                    if x < minx: minx = x
                    if x > maxx: maxx = x
                    if y < miny: miny = y
                    if y > maxy: maxy = y
        strip = [up[y][minx:maxx + 1] for y in range(miny, maxy + 1)]
        sh, sw = len(strip), len(strip[0])
        Vw, Vh = 1280, 800
        V = [[0] * Vw for _ in range(Vh)]
        x0 = (Vw - sw) // 2
        y0 = (Vh - sh) // 2 + y_shift
        for y in range(sh):
            V[y0 + y][x0:x0 + sw] = strip[y]
        print("upright strip: %dx%d pasted at (%d,%d) on %dx%d" % (sw, sh, x0, y0, Vw, Vh))
        if preview_path:
            write_png_gray(preview_path, V, Vw, Vh)
            print("preview saved: %s (screen-visible %dx%d)" % (preview_path, Vw, Vh))
        # 3) 面板显示映射是转置（可见 V = fb^T），故 fb 内容 P = V^T，即 800x1280
        img = [[V[c][r] for c in range(Vh)] for r in range(Vw)]
        w, h = Vh, Vw

    # 对最终 fb 内容做修补翻转（fbflip）
    if fbflip in ("", "none", "0"):
        pass
    elif fbflip == "flipud":
        img = img[::-1]
    elif fbflip == "fliplr":
        img = [row[::-1] for row in img]
    elif fbflip == "180":
        img = [row[::-1] for row in img[::-1]]
    else:
        raise SystemExit("fbflip must be one of: none, flipud, fliplr, 180")

    with open(dst, "w", newline="\n") as f:
        f.write("P3\n")
        f.write("# %s -> %d-color Linux boot logo (%dx%d, rotate=%s, fbflip=%s)\n" % (src.replace("\\", "/").split("/")[-1], ncolors, w, h, rotate, fbflip))
        f.write("%d %d\n255\n" % (w, h))
        for line in img:
            out = []
            for v in line:
                s = str(v)
                out.extend((s, s, s))
            for i in range(0, len(out), 12):
                chunk = out[i:i + 12]
                f.write(" ".join("%3s" % v for v in chunk))
                f.write("\n")
    print("wrote %s: %dx%d, %d colors, rotate=%s, fbflip=%s" % (dst, w, h, len(palette), rotate, fbflip))


if __name__ == "__main__":
    main()
